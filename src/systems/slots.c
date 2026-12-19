/* =============================================================================
 * systems/slots.c: save slots (see slots.h)
 *
 * Two halves, as in the header. The PURE half builds and reads text with
 * the pure helpers of systems/kvfile.h (kv_appendf, a printf piece at a time
 * into the caller's buffer; kv_parse, a callback per "key = value" line):
 * no file, no clock. The FILE half is the only part that touches the disk,
 * one small function per thing it does.
 *
 * Numbers go through SDL's printf and strtod, not the C library's: those
 * follow the computer's locale, and a player whose locale writes "245,25"
 * must still get a file every other computer reads.
 * ============================================================================= */

#include "systems/slots.h"

#include <math.h>     /* isfinite */
#include <SDL3/SDL.h>
#include "systems/kvfile.h"

/* What a sound slot's numbers stay inside. Not tuning (no designer changes
 * them): a number outside is a damaged file. An hour is 3600 seconds. */
#define SLOT_MAX_TIME 1.0e9   /* play_time, seconds (about 30 years) */
/* saved_at: 0 up to this. Room for a stamp in seconds, milliseconds or
 * nanoseconds since 1970 (nanoseconds reach it in the year 2096), and under
 * what 64 bits hold (about 9.2e18), so a number too long for 64 bits, which
 * SDL_strtoll hands back as that largest value, is told apart. 'LL' makes
 * the constant a 'long long': a plain 'long' is 32 bits on Windows. */
#define SLOT_MAX_STAMP 4000000000000000000LL

/* "value." starts every named value's key: "value.coins"; "text." every named
 * word's: "text.item.3.name". sizeof a char ARRAY counts its '\0', so the
 * prefix's length is one less. (For a 'const char *' pointer sizeof would
 * give the pointer's 8 bytes.) */
static const char VALUE_PREFIX[] = "value.";
#define VALUE_PREFIX_LEN (sizeof VALUE_PREFIX - 1)
static const char TEXT_PREFIX[] = "text.";
#define TEXT_PREFIX_LEN (sizeof TEXT_PREFIX - 1)

/* ---- Named values -------------------------------------------------------- */

void slot_data_clear(SlotData *d, int version)
{
    SDL_memset(d, 0, sizeof *d);   /* sizeof *d: the whole struct, not the pointer */
    d->version = version;
}

static bool name_char_ok(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '.' || c == '-';
}

bool slot_name_ok(const char *name)
{
    if (name == NULL || name[0] == '\0') return false;
    size_t n = 0;
    for (; name[n] != '\0'; n++) {
        if (n + 1 >= SLOT_NAME_LEN || !name_char_ok(name[n])) return false;
    }
    return true;
}

/* The index of the value called 'name', or -1. */
static int find_value(const SlotData *d, const char *name)
{
    for (int i = 0; i < d->value_count && i < SLOT_MAX_VALUES; i++) {
        if (SDL_strcmp(d->values[i].name, name) == 0) return i;
    }
    return -1;
}

bool slot_data_set(SlotData *d, const char *name, int value)
{
    if (!slot_name_ok(name)) return false;
    int i = find_value(d, name);
    if (i < 0) {
        if (d->value_count >= SLOT_MAX_VALUES) return false;
        i = d->value_count++;
        /* The whole name array is zeroed first, so the bytes after the '\0'
         * are 0 too and two equal tables compare equal byte for byte. */
        SDL_memset(d->values[i].name, 0, sizeof d->values[i].name);
        SDL_strlcpy(d->values[i].name, name, sizeof d->values[i].name);
    }
    d->values[i].value = value;
    return true;
}

int slot_data_get(const SlotData *d, const char *name, int fallback)
{
    const int i = (name != NULL) ? find_value(d, name) : -1;
    return i >= 0 ? d->values[i].value : fallback;
}

int slot_data_add(SlotData *d, const char *name, int delta)
{
    const int now = slot_data_get(d, name, 0) + delta;
    if (!slot_data_set(d, name, now)) return slot_data_get(d, name, 0);
    return now;
}

/* The one copy loop behind slot_data_set_text and slot_data_set_id: 'text'
 * into 'out' ('size' bytes), made into what the file's "key = value" line
 * carries back unchanged. Each character is looked at as an 'unsigned char':
 * a plain 'char' may be signed, and then a byte of 0x80 or more would be a
 * NEGATIVE number that slips under every "c < ' '" test.
 *   - a control character (below ' ', or 127) counts as a space;
 *   - a character past ASCII becomes ONE 'other': in UTF-8 it is a lead byte
 *     (0xC0 or more) and then continuation bytes (0x80 .. 0xBF), which are
 *     skipped, so an accented E (two bytes) gives one sign, not two;
 *   - spaces in front are skipped, spaces at the end are dropped (kv_parse
 *     trims both);
 *   - for an id ('id' true) anything outside slot_name_ok's alphabet,
 *     a space inside included, becomes '_'.
 * Returns false if any character had to be changed, dropped or cut. */
static bool copy_clean(char *out, size_t size, const char *text, bool id)
{
    if (out == NULL || size == 0) return false;
    SDL_memset(out, 0, size);   /* the unused tail is 0 too (see slot_data_set) */
    if (text == NULL) return true;
    const char other = id ? '_' : '?';
    bool same = true;
    size_t n = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c >= 0x80 && c < 0xC0) {   /* the rest of a character already replaced */
            same = false;
            continue;
        }
        if (c < ' ' || c == 127) c = ' ';
        if (c >= 0xC0 || (id && c != ' ' && !name_char_ok((char)c))) c = (unsigned char)other;
        if (c == ' ' && n == 0) {      /* spaces in front */
            same = false;
            continue;
        }
        if (n + 1 >= size) {           /* full: the rest is cut */
            same = false;
            break;
        }
        if (c != (unsigned char)text[i]) same = false;
        out[n++] = (char)c;
    }
    while (n > 0 && out[n - 1] == ' ') {   /* spaces at the end */
        out[--n] = '\0';
        same = false;
    }
    if (id) {
        for (size_t i = 0; i < n; i++) {   /* the spaces left are inside the name */
            if (out[i] != ' ') continue;
            out[i] = '_';
            same = false;
        }
    }
    return same;
}

void slot_data_set_text(char *out, size_t size, const char *text)
{
    (void)copy_clean(out, size, text, false);
}

/* The index of the word called 'name', or -1. */
static int find_string(const SlotData *d, const char *name)
{
    for (int i = 0; i < d->string_count && i < SLOT_MAX_STRINGS; i++) {
        if (SDL_strcmp(d->strings[i].name, name) == 0) return i;
    }
    return -1;
}

bool slot_data_set_str(SlotData *d, const char *name, const char *text)
{
    if (!slot_name_ok(name)) return false;
    int i = find_string(d, name);
    if (i < 0) {
        if (d->string_count >= SLOT_MAX_STRINGS) return false;
        i = d->string_count++;
        SDL_memset(d->strings[i].name, 0, sizeof d->strings[i].name);   /* zeroed tails: equal slots are equal byte for byte */
        SDL_strlcpy(d->strings[i].name, name, sizeof d->strings[i].name);
    }
    slot_data_set_text(d->strings[i].text, sizeof d->strings[i].text, text);   /* 'sizeof' the ARRAY: the field's size */
    return true;
}

const char *slot_data_get_str(const SlotData *d, const char *name, const char *fallback)
{
    const int i = (name != NULL) ? find_string(d, name) : -1;
    return i >= 0 ? d->strings[i].text : fallback;
}

bool slot_data_set_id(char *out, size_t size, const char *text)
{
    /* A name is at most SLOT_NAME_LEN-1 characters (slot_name_ok), whatever
     * the size of the array handed in. */
    return copy_clean(out, SDL_min(size, (size_t)SLOT_NAME_LEN), text, true);
}

/* ---- To text ------------------------------------------------------------- */

/* True if 'text' is something a "key = value" line carries back unchanged:
 * printable ASCII, no space at either end (kv_parse trims those). */
static bool text_ok(const char *text, size_t size)
{
    const size_t n = SDL_strnlen(text, size);
    if (n >= size) return false;   /* no '\0' inside the field */
    if (n > 0 && (text[0] == ' ' || text[n - 1] == ' ')) return false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)text[i];
        if (c < ' ' || c >= 127) return false;
    }
    return true;
}

/* An empty scene or checkpoint is allowed; otherwise it is a name. */
static bool id_ok(const char *id, size_t size)
{
    return SDL_strnlen(id, size) < size && (id[0] == '\0' || slot_name_ok(id));
}

/* Everything slot_encode must refuse rather than write wrongly. */
static bool data_ok(const SlotData *d)
{
    if (d->version < 0 || d->value_count < 0 || d->value_count > SLOT_MAX_VALUES) return false;
    if (d->string_count < 0 || d->string_count > SLOT_MAX_STRINGS) return false;
    if (!isfinite(d->play_time) || d->play_time < 0.0 || d->play_time > SLOT_MAX_TIME) return false;
    if (d->saved_at < 0 || d->saved_at > SLOT_MAX_STAMP) return false;
    if (!text_ok(d->label, sizeof d->label) || !id_ok(d->scene, sizeof d->scene) ||
        !id_ok(d->checkpoint, sizeof d->checkpoint)) {
        return false;
    }
    for (int i = 0; i < d->value_count; i++) {
        if (!slot_name_ok(d->values[i].name)) return false;
        for (int j = 0; j < i; j++) {   /* a name twice would read back as damage */
            if (SDL_strcmp(d->values[i].name, d->values[j].name) == 0) return false;
        }
    }
    for (int i = 0; i < d->string_count; i++) {
        if (!slot_name_ok(d->strings[i].name) || !text_ok(d->strings[i].text, sizeof d->strings[i].text)) return false;
        for (int j = 0; j < i; j++) {
            if (SDL_strcmp(d->strings[i].name, d->strings[j].name) == 0) return false;
        }
    }
    return true;
}

/* Appends "play_time = <seconds>\n": three decimals, the trailing zeros
 * cut ("245.250" -> "245.25", "12.000" -> "12"). */
static bool append_time(char *out, size_t size, size_t *used, double t)
{
    char num[48];
    (void)SDL_snprintf(num, sizeof num, "%.3f", t);
    size_t n = SDL_strlen(num);
    while (n > 0 && num[n - 1] == '0') num[--n] = '\0';
    if (n > 0 && num[n - 1] == '.') num[--n] = '\0';
    return kv_appendf(out, size, used, "play_time = %s\n", num);
}

int slot_encode(const SlotData *d, char *out, int size)
{
    if (out == NULL || size <= 0) return -1;
    out[0] = '\0';
    if (d == NULL || !data_ok(d)) return -1;
    size_t used = 0;
    const size_t cap = (size_t)size;

    /* Each kv_appendf returns false once the buffer is full; '&&' stops at
     * the first false, and a text that did not fit is never handed back. */
    bool ok = kv_appendf(out, cap, &used, "# save slot\n") &&
              kv_appendf(out, cap, &used, "format = %d\n", d->string_count > 0 ? 2 : 1) &&   /* 1 says "no words": an older build reads it */
              kv_appendf(out, cap, &used, "version = %d\n", d->version) &&
              kv_appendf(out, cap, &used, "label = %s\n", d->label) &&
              kv_appendf(out, cap, &used, "act = %d\n", d->act) &&
              kv_appendf(out, cap, &used, "scene = %s\n", d->scene) &&
              kv_appendf(out, cap, &used, "checkpoint = %s\n", d->checkpoint) &&
              append_time(out, cap, &used, d->play_time) &&
              kv_appendf(out, cap, &used, "saved_at = %lld\n", (long long)d->saved_at);
    for (int i = 0; ok && i < d->value_count; i++) {
        ok = kv_appendf(out, cap, &used, "%s%s = %d\n", VALUE_PREFIX, d->values[i].name, d->values[i].value);
    }
    for (int i = 0; ok && i < d->string_count; i++) {
        ok = kv_appendf(out, cap, &used, "%s%s = %s\n", TEXT_PREFIX, d->strings[i].name, d->strings[i].text);
    }
    ok = ok && kv_appendf(out, cap, &used, "end = 1\n");   /* last: the file was written whole */

    if (!ok) {
        out[0] = '\0';   /* nothing half-made is left for a caller to write by mistake */
        return -1;
    }
    return (int)used;
}

/* ---- From text ----------------------------------------------------------- */

/* The keys a sound slot must have, one bit each in Reader.seen. */
enum {
    SEEN_FORMAT = 1 << 0, SEEN_VERSION = 1 << 1, SEEN_LABEL = 1 << 2, SEEN_ACT = 1 << 3,
    SEEN_SCENE = 1 << 4, SEEN_CHECKPOINT = 1 << 5, SEEN_TIME = 1 << 6, SEEN_STAMP = 1 << 7,
    SEEN_END = 1 << 8,
    SEEN_ALL = (1 << 9) - 1
};

/* What kv_parse's callback fills, handed through as its 'ctx'. The slot is
 * built in HERE (a copy), and only copied to the caller's SlotData once the
 * whole text has proved sound: so a damaged file changes nothing. */
typedef struct Reader {
    SlotData data;
    int      game_version;   /* the newest this build reads */
    int      format;         /* the file's own: 1 (numbers only) or 2 (words too); 0 until its line is read */
    unsigned seen;           /* SEEN_* bits */
    bool     bad;            /* a line was damaged: the whole text is refused */
    bool     too_new;        /* a newer format or game version */
} Reader;

/* A whole base-10 number in int's range, into '*out'. */
static bool parse_int(const char *text, int *out)
{
    long v;
    if (!kv_parse_int(text, &v) || v < -2147483647L - 1 || v > 2147483647L) return false;
    *out = (int)v;
    return true;
}

/* A whole base-10 number of up to 64 bits, 0 .. SLOT_MAX_STAMP. ('long' is
 * 32 bits on Windows, so kv_parse_int would not do for a stamp in seconds
 * since 1970 * 1000.) The range check also refuses a number too long for 64
 * bits: SDL_strtoll gives the largest or smallest value for one. */
static bool parse_stamp(const char *text, Sint64 *out)
{
    char *end = NULL;
    const Sint64 v = SDL_strtoll(text, &end, 10);
    if (end == text || *end != '\0' || v < 0 || v > SLOT_MAX_STAMP) return false;
    *out = v;
    return true;
}

/* A decimal seconds count, finite and 0 .. SLOT_MAX_TIME. */
static bool parse_time(const char *text, double *out)
{
    char *end = NULL;
    const double v = SDL_strtod(text, &end);
    if (end == text || *end != '\0' || !isfinite(v) || v < 0.0 || v > SLOT_MAX_TIME) return false;
    *out = v;
    return true;
}

/* Copies a label, scene or checkpoint into its field; damage if it does not
 * fit or is not what slot_encode writes. 'size' is the FIELD's sizeof. */
static void read_text(Reader *r, char *field, size_t size, const char *value, bool is_id)
{
    const size_t len = SDL_strlen(value);
    if (len >= size || (is_id && value[0] != '\0' && !slot_name_ok(value)) || !text_ok(value, size)) {
        r->bad = true;
        return;
    }
    SDL_memcpy(field, value, len + 1);   /* the '\0' too; the tail was zeroed with the Reader */
}

/* One of the fixed keys; returns its SEEN_* bit, or 0 for a key this
 * format never writes. */
static unsigned read_fixed(Reader *r, const char *key, const char *value)
{
    SlotData *d = &r->data;
    int n = 0;
    if (SDL_strcmp(key, "format") == 0) {
        if (!parse_int(value, &n)) r->bad = true;
        else if (n > SLOT_FORMAT) r->too_new = true;
        else if (n < 1) r->bad = true;
        else r->format = n;
        return SEEN_FORMAT;
    }
    if (SDL_strcmp(key, "version") == 0) {
        if (!parse_int(value, &d->version) || d->version < 0) r->bad = true;
        else if (d->version > r->game_version) r->too_new = true;
        return SEEN_VERSION;
    }
    if (SDL_strcmp(key, "act") == 0) {
        if (!parse_int(value, &d->act)) r->bad = true;
        return SEEN_ACT;
    }
    if (SDL_strcmp(key, "label") == 0) {
        read_text(r, d->label, sizeof d->label, value, false);
        return SEEN_LABEL;
    }
    if (SDL_strcmp(key, "scene") == 0) {
        read_text(r, d->scene, sizeof d->scene, value, true);
        return SEEN_SCENE;
    }
    if (SDL_strcmp(key, "checkpoint") == 0) {
        read_text(r, d->checkpoint, sizeof d->checkpoint, value, true);
        return SEEN_CHECKPOINT;
    }
    if (SDL_strcmp(key, "play_time") == 0) {
        if (!parse_time(value, &d->play_time)) r->bad = true;
        return SEEN_TIME;
    }
    if (SDL_strcmp(key, "saved_at") == 0) {
        if (!parse_stamp(value, &d->saved_at)) r->bad = true;
        return SEEN_STAMP;
    }
    if (SDL_strcmp(key, "end") == 0) {
        if (SDL_strcmp(value, "1") != 0) r->bad = true;
        return SEEN_END;
    }
    return 0;
}

/* A "value.<name> = <int>" line. A name twice is damage (slot_encode never
 * writes one twice), as is a table that would overflow. */
static void read_value(Reader *r, const char *name, const char *value)
{
    int v = 0;
    if (!slot_name_ok(name) || !parse_int(value, &v) || find_value(&r->data, name) >= 0 ||
        !slot_data_set(&r->data, name, v)) {
        r->bad = true;
    }
}

/* A "text.<name> = <words>" line: damage for a name twice, a table that
 * would overflow, or words slot_encode would not write. */
static void read_string(Reader *r, const char *name, const char *value)
{
    SlotData *d = &r->data;
    const size_t len = SDL_strlen(value);
    if (!slot_name_ok(name) || find_string(d, name) >= 0 || len >= SLOT_STR_LEN || !text_ok(value, SLOT_STR_LEN) ||
        !slot_data_set_str(d, name, value) || SDL_strcmp(d->strings[d->string_count - 1].text, value) != 0) {
        r->bad = true;
    }
}

/* kv_parse calls this once per "key = value" line. The three strings live
 * in kv_parse's own buffers and die after the call: what is kept is copied. */
static void on_entry(void *ctx, const char *section, const char *key, const char *value)
{
    Reader *r = ctx;   /* 'void *' converts to any object pointer in C, no cast needed */
    if (section[0] != '\0') {   /* a slot has no [sections] */
        r->bad = true;
        return;
    }
    if (SDL_strncmp(key, VALUE_PREFIX, VALUE_PREFIX_LEN) == 0) {
        read_value(r, key + VALUE_PREFIX_LEN, value);
        return;
    }
    if (SDL_strncmp(key, TEXT_PREFIX, TEXT_PREFIX_LEN) == 0) {
        read_string(r, key + TEXT_PREFIX_LEN, value);
        return;
    }
    const unsigned bit = read_fixed(r, key, value);
    if (bit == 0 || (r->seen & bit) != 0) r->bad = true;   /* unknown, or said twice */
    r->seen |= bit;
}

SlotStatus slot_decode(SlotData *out, const char *text, int game_version)
{
    if (out == NULL || text == NULL) return SLOT_DAMAGED;
    /* A Reader holds a whole SlotData (about 3.5 KB): small enough for the
     * stack, so it lives there, zeroed first. */
    Reader r;
    SDL_memset(&r, 0, sizeof r);
    r.game_version = game_version;
    /* kv_parse counts the lines it had to skip or cut (words with no '=', a
     * value too long): slot_encode writes none, so any is damage, even
     * between lines that are sound. */
    const int bad_lines = kv_parse(text, on_entry, &r);

    /* A newer file is "too new" even if this build cannot make sense of the
     * rest of it: its keys may be ones this format does not know. */
    if (r.too_new) return SLOT_TOO_NEW;
    if (r.bad || bad_lines > 0 || r.seen != SEEN_ALL) return SLOT_DAMAGED;
    if (r.data.string_count > 0 && r.format < 2) return SLOT_DAMAGED;   /* words in a file that says it has none */
    SDL_memcpy(out, &r.data, sizeof *out);   /* the caller's slot changes only here */
    return SLOT_OK;
}

/* ---- Summaries ----------------------------------------------------------- */

void slot_summary_make(SlotSummary *out, SlotStatus status, const SlotData *d, const SlotSummaryKeys *keys)
{
    SDL_memset(out, 0, sizeof *out);
    out->status = (int)status;
    if (status != SLOT_OK || d == NULL) return;
    out->play_time = d->play_time;
    out->saved_at = d->saved_at;
    out->act = d->act;
    SDL_strlcpy(out->label, d->label, sizeof out->label);
    SDL_strlcpy(out->scene, d->scene, sizeof out->scene);
    for (int i = 0; keys != NULL && i < SLOT_SUMMARY_NUMBERS; i++) {
        out->number[i] = keys->name[i][0] != '\0' ? slot_data_get(d, keys->name[i], 0) : 0;
    }
}

int slot_latest(const SlotSummary *list, int count, SlotFilter accept, void *user)
{
    int best = -1;
    for (int i = 0; i < count; i++) {
        if (list[i].status != SLOT_OK) continue;
        if (accept != NULL && !accept(&list[i], user)) continue;   /* the game passes this one by */
        if (best < 0 || list[i].saved_at > list[best].saved_at) best = i;   /* '>': the lower index keeps a tie */
    }
    return best;
}

void slot_time_text(double seconds, char *out, size_t size)
{
    if (out == NULL || size == 0) return;
    const long secs = (isfinite(seconds) && seconds > 0.0 && seconds < SLOT_MAX_TIME) ? (long)seconds : 0;
    if (secs >= 3600) {
        (void)SDL_snprintf(out, size, "%ld:%02ld:%02ld", secs / 3600, secs / 60 % 60, secs % 60);
    } else {
        (void)SDL_snprintf(out, size, "%ld:%02ld", secs / 60, secs % 60);
    }
}

/* ---- The files ----------------------------------------------------------- */

void save_slots_init(SaveSlots *s, const char *folder, const char *prefix, int first, int count, int game_version)
{
    SDL_memset(s, 0, sizeof *s);   /* every summary SLOT_EMPTY (0) */
    s->first = SDL_clamp(first, 0, 1);
    s->count = SDL_clamp(count, 1, (int)SAVE_SLOTS_MAX);
    s->game_version = game_version;
    const char *p = (prefix != NULL && slot_name_ok(prefix)) ? prefix : "slot";
    SDL_strlcpy(s->prefix, p, sizeof s->prefix);
    if (folder == NULL || folder[0] == '\0') return;   /* unattended: never touch player files */

    /* Copy the folder with a '/' at its end, unless it does not fit with room
     * for a file name: then saving is off, rather than writing to a cut path. */
    const size_t len = SDL_strlen(folder);
    const bool slash = folder[len - 1] == '/' || folder[len - 1] == '\\';
    if (len + 2 + SAVE_SLOTS_PREFIX + 16 >= sizeof s->folder) {
        SDL_Log("Save slots: the save folder's path is too long; saving is off");
        return;
    }
    SDL_memcpy(s->folder, folder, len);
    if (!slash) s->folder[len] = '/';
}

void save_slots_set_writable(SaveSlots *s, bool writable)
{
    s->read_only = !writable;
}

void save_slots_summary_keys(SaveSlots *s, const char *first_name, const char *second_name)
{
    const char *const names[SLOT_SUMMARY_NUMBERS] = { first_name, second_name };
    SDL_memset(&s->keys, 0, sizeof s->keys);
    for (int i = 0; i < SLOT_SUMMARY_NUMBERS; i++) {
        if (slot_name_ok(names[i])) SDL_strlcpy(s->keys.name[i], names[i], sizeof s->keys.name[i]);
    }
}

/* Is 'slot' one of this set's numbers (first .. first + count - 1)? */
static bool slot_in_range(const SaveSlots *s, int slot)
{
    return slot >= s->first && slot < s->first + s->count;
}

/* The full path of slot number 'slot's file into 'out'. False if there is no
 * folder (unattended) or the slot is out of range. */
static bool slot_path(const SaveSlots *s, int slot, char *out, size_t size)
{
    if (s->folder[0] == '\0' || !slot_in_range(s, slot)) return false;
    const int n = SDL_snprintf(out, size, "%s%s_%d.cfg", s->folder, s->prefix, slot);
    return n > 0 && (size_t)n < size;
}

/* Reads slot 'slot's file into 'out' ('size' bytes) and '\0'-ends it.
 * SLOT_EMPTY if there is no file (or unattended); SLOT_DAMAGED if it could
 * not be read whole or is too big to be a slot; SLOT_OK if 'out' has it. */
static SlotStatus read_file(const SaveSlots *s, int slot, char *out, size_t size)
{
    out[0] = '\0';
    char path[SAVE_SLOTS_PATH + 64];
    if (!slot_path(s, slot, path, sizeof path)) return SLOT_EMPTY;
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");   /* NULL: no file yet (the usual case) */
    if (io == NULL) return SLOT_EMPTY;

    const Sint64 file_size = SDL_GetIOSize(io);
    bool ok = file_size >= 0 && file_size < (Sint64)size;   /* room for the '\0' */
    if (ok) {
        const size_t got = SDL_ReadIO(io, out, (size_t)file_size);
        ok = got == (size_t)file_size;
        out[ok ? got : 0] = '\0';
    }
    if (!SDL_CloseIO(io)) ok = false;
    if (!ok) {
        out[0] = '\0';
        SDL_Log("Save slots: could not read %s (or it is too big)", path);
    }
    return ok ? SLOT_OK : SLOT_DAMAGED;
}

/* Reads and decodes one slot into '*out' (unchanged unless SLOT_OK). */
static SlotStatus load_one(const SaveSlots *s, int slot, SlotData *out)
{
    char text[SLOT_TEXT_MAX];
    SlotStatus st = read_file(s, slot, text, sizeof text);
    if (st != SLOT_OK) return st;
    st = slot_decode(out, text, s->game_version);
    if (st != SLOT_OK) SDL_Log("Save slots: slot %d is %s", slot, st == SLOT_TOO_NEW ? "from a newer version" : "damaged");
    return st;
}

int save_slots_scan(SaveSlots *s)
{
    int used = 0;
    for (int i = 0; i < s->count; i++) {
        SlotData d;   /* on the stack: about 3.5 KB, once per slot */
        slot_data_clear(&d, 0);
        const SlotStatus st = load_one(s, s->first + i, &d);
        slot_summary_make(&s->summary[i], st, &d, &s->keys);
        if (st == SLOT_OK) used++;
    }
    return used;
}

bool save_slots_save(SaveSlots *s, int slot, const SlotData *d)
{
    char path[SAVE_SLOTS_PATH + 64];
    if (d == NULL || s->read_only || !slot_path(s, slot, path, sizeof path)) return false;
    char text[SLOT_TEXT_MAX];
    const int len = slot_encode(d, text, (int)sizeof text);
    if (len < 0) {
        SDL_Log("Save slots: slot %d's data cannot be written (a bad name or text)", slot);
        return false;
    }
    if (!kv_write_file(path, text, (size_t)len)) return false;   /* atomic: a .tmp renamed over */
    slot_summary_make(&s->summary[slot - s->first], SLOT_OK, d, &s->keys);
    return true;
}

SlotStatus save_slots_load(SaveSlots *s, int slot, SlotData *out)
{
    if (out == NULL || !slot_in_range(s, slot)) return SLOT_EMPTY;
    const SlotStatus st = load_one(s, slot, out);
    slot_summary_make(&s->summary[slot - s->first], st, out, &s->keys);
    return st;
}

bool save_slots_delete(SaveSlots *s, int slot)
{
    char path[SAVE_SLOTS_PATH + 64];
    if (s->read_only || !slot_path(s, slot, path, sizeof path)) return false;
    /* A file that is not there is already deleted: only one that IS there
     * and will not go is a failure. */
    if (SDL_GetPathInfo(path, NULL) && !SDL_RemovePath(path)) {
        SDL_Log("Save slots: could not delete %s: %s", path, SDL_GetError());
        return false;
    }
    slot_summary_make(&s->summary[slot - s->first], SLOT_EMPTY, NULL, NULL);
    return true;
}

int save_slots_continue(const SaveSlots *s, SlotFilter accept, void *user)
{
    const int i = slot_latest(s->summary, s->count, accept, user);
    return i < 0 ? -1 : s->first + i;
}
