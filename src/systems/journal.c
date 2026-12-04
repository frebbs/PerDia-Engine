/* =============================================================================
 * systems/journal.c: the journal's entries and their text form (see journal.h)
 *
 * Two halves: the list (add once by key, change, complete, read marks,
 * counts and newest-first lists) and the text round trip (escaping each
 * string so any byte survives a "key = value" line, cutting long ones into
 * pieces, and reading them back).
 *
 * Every string field is written by set_string, which zeroes the whole array
 * first: so the bytes after the '\0' are always zero, and a journal read
 * back from text is equal BYTE FOR BYTE to the one written (the labs
 * compare states that way).
 * ============================================================================= */

#include "systems/journal.h"

#include <math.h>    /* isfinite */
#include <SDL3/SDL.h>
#include "systems/kvfile.h"

/* The longest piece of an escaped string on one line: below kvfile's
 * KV_MAX_VALUE (159 bytes and a '\0'), with room for the last escape. */
enum { PIECE_MAX = 120 };

/* The text form's version, written first: a later form can read older ones. */
static const int FORMAT_VERSION = 1;

/* Copies 'src' (NULL: empty) into 'dst' ('size' bytes), cut to fit, with
 * every byte after the text zeroed (see the top of the file). */
static void set_string(char *dst, size_t size, const char *src)
{
    SDL_memset(dst, 0, size);
    if (src != NULL) SDL_strlcpy(dst, src, size);
}

/* True if 'category' is a real category, or JOURNAL_ANY and 'any_ok'. */
static bool category_ok(int category, bool any_ok)
{
    return (any_ok && category == JOURNAL_ANY) || (category >= 0 && category < JOURNAL_MAX_CATEGORIES);
}

/* Does entry 'e' belong to 'category' (JOURNAL_ANY: every entry does)? */
static bool in_category(const JournalEntry *e, int category)
{
    return category == JOURNAL_ANY || e->category == category;
}

void journal_init(Journal *j, JournalFull when_full)
{
    SDL_memset(j, 0, sizeof *j);   /* 'sizeof *j': the whole Journal, not the pointer */
    j->when_full = when_full;
}

/* Removes entry 'index', moving the newer ones down a place (memmove:
 * the two ranges overlap), and zeroes the slot freed at the end. */
static void remove_at(Journal *j, int index)
{
    const int after = j->count - index - 1;
    if (after > 0) SDL_memmove(&j->entries[index], &j->entries[index + 1], (size_t)after * sizeof j->entries[0]);
    j->count--;
    SDL_memset(&j->entries[j->count], 0, sizeof j->entries[0]);
}

JournalAdd journal_add(Journal *j, int category, const char *key, const char *title, const char *text, double time)
{
    if (key == NULL || key[0] == '\0' || !category_ok(category, false)) return JOURNAL_BAD;
    if (journal_find(j, key) >= 0) return JOURNAL_KNOWN;
    if (j->count >= JOURNAL_MAX_ENTRIES) {
        if (j->when_full != JOURNAL_FULL_DROP_OLDEST) return JOURNAL_FULL;
        remove_at(j, 0);
        j->dropped++;
    }
    JournalEntry *e = &j->entries[j->count];
    SDL_memset(e, 0, sizeof *e);
    e->time = time;
    e->category = category;
    set_string(e->key, sizeof e->key, key);
    set_string(e->title, sizeof e->title, title);
    set_string(e->text, sizeof e->text, text);
    j->count++;
    return JOURNAL_ADDED;
}

int journal_find(const Journal *j, const char *key)
{
    if (key == NULL) return -1;
    for (int i = 0; i < j->count; i++) {
        /* strncmp, not strcmp: a stored key was cut to JOURNAL_MAX_KEY - 1,
         * so a longer key given again still finds it. */
        if (SDL_strncmp(j->entries[i].key, key, JOURNAL_MAX_KEY - 1) == 0) return i;
    }
    return -1;
}

const JournalEntry *journal_entry(const Journal *j, int index)
{
    return (index >= 0 && index < j->count) ? &j->entries[index] : NULL;
}

bool journal_revise(Journal *j, const char *key, const char *title, const char *text, double time)
{
    const int i = journal_find(j, key);
    if (i < 0) return false;
    JournalEntry *e = &j->entries[i];
    if (title != NULL) set_string(e->title, sizeof e->title, title);
    if (text != NULL) set_string(e->text, sizeof e->text, text);
    e->time = time;
    e->read = false;
    return true;
}

bool journal_complete(Journal *j, const char *key, double time)
{
    const int i = journal_find(j, key);
    if (i < 0 || j->entries[i].done) return false;
    j->entries[i].done = true;
    j->entries[i].read = false;
    j->entries[i].time = time;
    return true;
}

void journal_mark_read(Journal *j, int index)
{
    if (index >= 0 && index < j->count) j->entries[index].read = true;
}

void journal_mark_all_read(Journal *j, int category)
{
    for (int i = 0; i < j->count; i++) {
        if (in_category(&j->entries[i], category)) j->entries[i].read = true;
    }
}

int journal_count(const Journal *j, int category)
{
    return journal_list(j, category, NULL, 0);
}

int journal_unread(const Journal *j, int category)
{
    int n = 0;
    for (int i = 0; i < j->count; i++) {
        if (in_category(&j->entries[i], category) && !j->entries[i].read) n++;
    }
    return n;
}

int journal_list(const Journal *j, int category, int *out, int max)
{
    int n = 0;
    for (int i = j->count - 1; i >= 0; i--) {   /* from the newest down */
        if (!in_category(&j->entries[i], category)) continue;
        if (out != NULL && n < max) out[n] = i;
        n++;
    }
    return n;
}

bool journal_equal(const Journal *a, const Journal *b)
{
    if (a->count != b->count) return false;
    for (int i = 0; i < a->count; i++) {
        const JournalEntry *x = &a->entries[i], *y = &b->entries[i];
        if (x->time != y->time || x->category != y->category || x->read != y->read || x->done != y->done ||
            SDL_strcmp(x->key, y->key) != 0 || SDL_strcmp(x->title, y->title) != 0 ||
            SDL_strcmp(x->text, y->text) != 0) {
            return false;
        }
    }
    return true;
}

/* ---- Escaping ---------------------------------------------------------------- */

/* Writes byte 'c' as it goes on a line into 'out' (room for 4 and a '\0');
 * returns how many bytes. A space is escaped only at the start of a piece
 * ('edge'): kv_parse trims spaces round a value (the last one of a piece is
 * mended by write_string). */
static size_t escape_byte(unsigned char c, bool edge, char *out)
{
    static const char HEX[] = "0123456789ABCDEF";
    switch (c) {
    case '\\': SDL_memcpy(out, "\\\\", 3); return 2;
    case '\n': SDL_memcpy(out, "\\n", 3); return 2;
    case '\r': SDL_memcpy(out, "\\r", 3); return 2;
    case '\t': SDL_memcpy(out, "\\t", 3); return 2;
    case ' ':
        if (edge) { SDL_memcpy(out, "\\s", 3); return 2; }
        break;
    default:
        if (c < 0x20 || c == 0x7f) {   /* other control bytes: \xHH */
            out[0] = '\\'; out[1] = 'x'; out[2] = HEX[c >> 4]; out[3] = HEX[c & 15]; out[4] = '\0';
            return 4;
        }
        break;
    }
    out[0] = (char)c;   /* everything else as it is, UTF-8 included */
    out[1] = '\0';
    return 1;
}

/* Appends string 's' as lines '<prefix>.<n>.<field> = ...', the first piece
 * under 'field' and each further one under 'field+', at most PIECE_MAX
 * escaped bytes a line. Nothing for an empty string. */
static bool write_string(char *buffer, size_t size, size_t *used, const char *prefix, int n, const char *field,
                         const char *s)
{
    const size_t len = SDL_strlen(s);
    size_t pos = 0;
    for (bool first = true; pos < len; first = false) {
        char piece[PIECE_MAX + 8];   /* + room for mending the last space */
        size_t plen = 0;
        const size_t start = pos;
        while (pos < len) {
            char one[5];
            const size_t k = escape_byte((unsigned char)s[pos], pos == start, one);
            if (plen + k > PIECE_MAX) break;
            SDL_memcpy(piece + plen, one, k);
            plen += k;
            pos++;
        }
        /* A space last in the piece would be trimmed away: escape it. (A
         * space byte on the line is always a plain space: no escape ends in one.) */
        if (plen > 0 && piece[plen - 1] == ' ') {
            piece[plen - 1] = '\\';
            piece[plen++] = 's';
        }
        piece[plen] = '\0';
        if (!kv_appendf(buffer, size, used, "%s.%d.%s%s = %s\n", prefix, n, field, first ? "" : "+", piece)) {
            return false;
        }
    }
    return true;
}

/* The value of hex digit 'c', or -1. */
static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Reads escaped 'value' into 'dst' ('size' bytes) after the 'from' bytes
 * already there (0: replace), cut to fit. An escape it does not know gives
 * its character as it is. */
static void unescape_into(char *dst, size_t size, size_t from, const char *value)
{
    size_t n = from;
    for (const char *p = value; *p != '\0' && n + 1 < size; p++) {
        char c = *p;
        if (c == '\\' && p[1] != '\0') {
            p++;
            switch (*p) {
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 's': c = ' '; break;
            case 'x': {
                const int hi = hex_value(p[1]), lo = hi >= 0 ? hex_value(p[2]) : -1;
                if (lo >= 0) {
                    c = (char)(hi * 16 + lo);
                    p += 2;
                } else {
                    c = 'x';
                }
                break;
            }
            default: c = *p; break;   /* '\\' and anything else */
            }
        }
        dst[n++] = c;
    }
    SDL_memset(dst + n, 0, size - n);   /* the '\0', and zeroes after it */
}

/* ---- The text form ------------------------------------------------------------- */

bool journal_encode(const Journal *j, const char *prefix, char *buffer, size_t size, size_t *used)
{
    if (prefix == NULL || prefix[0] == '\0') return false;
    if (!kv_appendf(buffer, size, used, "%s.version = %d\n", prefix, FORMAT_VERSION)) return false;
    for (int i = 0; i < j->count; i++) {
        const JournalEntry *e = &j->entries[i];
        /* %.17g: enough digits that reading them back gives the same double.
         * Written with SDL_snprintf and read with SDL_strtod (decode_field):
         * ONE family for both ways, as systems/slots.c does, so the two can
         * never disagree about how a number is spelt. A stamp that is not a
         * number (NaN, infinity) is written as 0: the reader refuses those. */
        char time[40];
        (void)SDL_snprintf(time, sizeof time, "%.17g", isfinite(e->time) ? e->time : 0.0);
        if (!kv_appendf(buffer, size, used, "%s.%d.cat = %d\n%s.%d.time = %s\n%s.%d.read = %d\n%s.%d.done = %d\n",
                        prefix, i, e->category, prefix, i, time, prefix, i, e->read ? 1 : 0, prefix, i,
                        e->done ? 1 : 0) ||
            !write_string(buffer, size, used, prefix, i, "key", e->key) ||
            !write_string(buffer, size, used, prefix, i, "title", e->title) ||
            !write_string(buffer, size, used, prefix, i, "text", e->text)) {
            return false;
        }
    }
    return true;
}

/* Reads one string field: 'field' replaces, 'field+' appends. True if
 * 'name' was one of the two. */
static bool decode_string(const char *name, const char *field, char *dst, size_t size, const char *value)
{
    const size_t flen = SDL_strlen(field);
    if (SDL_strncmp(name, field, flen) != 0) return false;
    if (name[flen] == '\0') {
        unescape_into(dst, size, 0, value);
        return true;
    }
    if (name[flen] == '+' && name[flen + 1] == '\0') {
        unescape_into(dst, size, SDL_strlen(dst), value);
        return true;
    }
    return false;
}

/* Reads field 'name' of entry 'e' from 'value'. */
static void decode_field(JournalEntry *e, const char *name, const char *value)
{
    long n = 0;
    if (SDL_strcmp(name, "cat") == 0) {
        if (kv_parse_int(value, &n)) e->category = (n >= 0 && n < JOURNAL_MAX_CATEGORIES) ? (int)n : -1;
    } else if (SDL_strcmp(name, "time") == 0) {
        /* 'end' is set to where the number stopped: all of the value must
         * be the number, and it must be finite ("nan" and "inf" are numbers
         * to strtod). Anything else leaves the stamp as it was (0 in a
         * journal being read). */
        char *end = NULL;
        const double t = SDL_strtod(value, &end);
        if (end != value && *end == '\0' && isfinite(t)) e->time = t;
    } else if (SDL_strcmp(name, "read") == 0) {
        e->read = kv_parse_int(value, &n) && n != 0;
    } else if (SDL_strcmp(name, "done") == 0) {
        e->done = kv_parse_int(value, &n) && n != 0;
    } else if (!decode_string(name, "key", e->key, sizeof e->key, value) &&
               !decode_string(name, "title", e->title, sizeof e->title, value)) {
        decode_string(name, "text", e->text, sizeof e->text, value);
    }
}

bool journal_decode_kv(Journal *j, const char *prefix, const char *key, const char *value)
{
    if (prefix == NULL || key == NULL || value == NULL) return false;
    const size_t plen = SDL_strlen(prefix);
    if (plen == 0 || SDL_strncmp(key, prefix, plen) != 0 || key[plen] != '.') return false;
    const char *rest = key + plen + 1;   /* "version", or "<n>.<field>" */
    if (SDL_strcmp(rest, "version") == 0) return true;   /* only one form so far */
    char *end = NULL;
    const long index = SDL_strtol(rest, &end, 10);
    if (end == rest || *end != '.') return false;
    if (index < 0 || index >= JOURNAL_MAX_ENTRIES) return true;   /* the journal's, but no room: skipped */
    JournalEntry *e = &j->entries[index];
    decode_field(e, end + 1, value);
    if (j->count < (int)index + 1) j->count = (int)index + 1;
    return true;
}

/* kv_parse's callback for journal_decode: hands each line on. */
typedef struct DecodeCtx {
    Journal    *journal;
    const char *prefix;
} DecodeCtx;

static void decode_line(void *ctx, const char *section, const char *key, const char *value)
{
    (void)section;   /* the prefix, not the section, says which lines are the journal's */
    const DecodeCtx *d = ctx;
    journal_decode_kv(d->journal, d->prefix, key, value);
}

void journal_decode_end(Journal *j)
{
    int kept = 0;
    for (int i = 0; i < j->count; i++) {
        const JournalEntry *e = &j->entries[i];
        bool keep = e->key[0] != '\0' && category_ok(e->category, false);
        for (int k = 0; keep && k < kept; k++) {
            if (SDL_strcmp(j->entries[k].key, e->key) == 0) keep = false;   /* seen already: the first stays */
        }
        if (!keep) continue;
        /* Moved down over a gap; memcpy, not '=': it copies the padding
         * bytes too, so equal journals stay equal byte for byte. */
        if (kept != i) SDL_memcpy(&j->entries[kept], e, sizeof *e);
        kept++;
    }
    for (int i = kept; i < JOURNAL_MAX_ENTRIES; i++) SDL_memset(&j->entries[i], 0, sizeof j->entries[i]);
    j->count = kept;
}

void journal_decode(Journal *j, const char *prefix, const char *text, JournalFull when_full)
{
    journal_init(j, when_full);
    if (text == NULL) return;
    DecodeCtx ctx = { j, prefix };
    (void)kv_parse(text, decode_line, &ctx);   /* bad lines are skipped: the entries that read are kept */
    journal_decode_end(j);
}
