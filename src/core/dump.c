/* =============================================================================
 * core/dump.c: a described struct as text, as JSON and as a fingerprint
 * (see dump.h)
 *
 * One WALK over the description serves all three: it builds each field's
 * path in a buffer, decides what is shown (the part asked for, live slots,
 * the quiet parts), and hands every value to the walk's 'value' function,
 * which writes a line, a JSON member, or folds it into the hash.
 * ============================================================================= */

#include "core/dump.h"

#include <stdarg.h>
#include <stdio.h>   /* snprintf: %.9g for floats, from the C library on every system */
#include <SDL3/SDL.h>

enum { PATH_MAX_LEN = 256, VALUE_MAX_LEN = 512 };

/* ---- Where the text goes --------------------------------------------------------- */

static void buffer_write(void *user, const char *text, size_t len)
{
    DumpBuffer *b = user;
    if (b->cap == 0) return;
    const size_t room = b->cap - 1 - b->len;   /* one byte kept for the 0 at the end */
    const size_t n = SDL_min(len, room);
    SDL_memcpy(b->text + b->len, text, n);
    b->len += n;
    b->text[b->len] = '\0';
    if (n < len) b->full = true;
}

DumpOut dump_to_buffer(DumpBuffer *b)
{
    if (b->cap > 0) b->text[SDL_min(b->len, b->cap - 1)] = '\0';
    return (DumpOut){ buffer_write, b };
}

static void file_write(void *user, const char *text, size_t len)
{
    (void)SDL_WriteIO((SDL_IOStream *)user, text, len);   /* a short write shows as a short file; the caller checks the close */
}

DumpOut dump_to_file(SDL_IOStream *io)
{
    return (DumpOut){ file_write, io };
}

void dump_printf(DumpOut out, const char *format, ...)
{
    char text[1024];
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(text, sizeof text, format, args);
    va_end(args);
    if (n > 0) out.write(out.user, text, SDL_min((size_t)n, sizeof text - 1));
}

/* ---- Reading one value ----------------------------------------------------------- */

/* A whole number of 'size' bytes at 'at', signed or not, as 64 bits. memcpy
 * into a variable of the right size: the field may sit at any offset. */
static Sint64 read_int(const void *at, size_t size, bool is_signed)
{
    switch (size) {
    case 1: { Sint8 s; Uint8 u; SDL_memcpy(&s, at, 1); SDL_memcpy(&u, at, 1); return is_signed ? s : u; }
    case 2: { Sint16 s; Uint16 u; SDL_memcpy(&s, at, 2); SDL_memcpy(&u, at, 2); return is_signed ? s : u; }
    case 4: { Sint32 s; Uint32 u; SDL_memcpy(&s, at, 4); SDL_memcpy(&u, at, 4); return is_signed ? s : (Sint64)u; }
    default: { Sint64 s; SDL_memcpy(&s, at, 8); return s; }
    }
}

static float read_float(const void *at)
{
    float f;
    SDL_memcpy(&f, at, sizeof f);
    return f;
}

/* A float as text that reads back to the same bits (or nan, inf, -inf;
 * between double quotes for JSON, which has no such numbers). */
static void float_text(char *out, size_t size, double v, bool is_double, bool json)
{
    if (SDL_isnan(v)) SDL_strlcpy(out, json ? "\"nan\"" : "nan", size);
    else if (SDL_isinf(v)) SDL_strlcpy(out, v > 0 ? (json ? "\"inf\"" : "inf") : (json ? "\"-inf\"" : "-inf"), size);
    else snprintf(out, size, is_double ? "%.17g" : "%.9g", v);
}

/* An enum's or a bit's name, or NULL. */
static const char *name_of(const DescNames *n, int value)
{
    if (n == NULL) return NULL;
    if (n->names != NULL && value >= 0 && value < n->count && n->names[value] != NULL) return n->names[value];
    return n->name_of != NULL ? n->name_of(value) : NULL;
}

static void flags_text(char *out, size_t size, const DescNames *names, Uint64 bits)
{
    if (bits == 0 || names == NULL) {
        snprintf(out, size, bits == 0 ? "0" : "0x%llx", (unsigned long long)bits);
        return;
    }
    out[0] = '\0';
    for (int b = 0; b < 64; b++) {
        if (!(bits & (1ull << b))) continue;
        char one[64];
        const char *name = name_of(names, b);
        if (name != NULL) SDL_strlcpy(one, name, sizeof one);
        else snprintf(one, sizeof one, "bit%d", b);
        if (out[0] != '\0') SDL_strlcat(out, "|", size);
        SDL_strlcat(out, one, size);
    }
}

/* Text between double quotes, with " and \ escaped and control characters
 * as \u00XX (so the same text serves the dump and JSON). At most 'max' bytes
 * are read: a char array need not end in 0. */
static void quoted(char *out, size_t size, const char *text, size_t max)
{
    size_t o = 0;
    if (size < 3) return;
    out[o++] = '"';
    for (size_t i = 0; i < max && text[i] != '\0' && o + 8 < size; i++) {
        const unsigned char c = (unsigned char)text[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, size - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o++] = '"';
    out[o] = '\0';
}

/* One value as text: 'json' quotes enums and bits and writes a Vec3 as an
 * array; otherwise the dump's own forms (see dump.h). */
static void value_text(char *out, size_t size, const DescField *f, const void *at, bool json)
{
    char a[64], b[64], c[64];
    switch (f->kind) {
    case DESC_BOOL: { bool v; SDL_memcpy(&v, at, sizeof v); SDL_strlcpy(out, v ? "true" : "false", size); return; }
    case DESC_INT:  snprintf(out, size, "%lld", (long long)read_int(at, f->size, true)); return;
    case DESC_UINT: snprintf(out, size, "%llu", (unsigned long long)read_int(at, f->size, false)); return;
    case DESC_FLOAT:
    case DESC_DOUBLE: {
        double v;
        if (f->kind == DESC_FLOAT) v = read_float(at);
        else SDL_memcpy(&v, at, sizeof v);
        float_text(out, size, v, f->kind == DESC_DOUBLE, json);
        return;
    }
    case DESC_VEC3: {
        const unsigned char *p = at;
        float_text(a, sizeof a, read_float(p), false, json);
        float_text(b, sizeof b, read_float(p + sizeof(float)), false, json);
        float_text(c, sizeof c, read_float(p + 2 * sizeof(float)), false, json);
        snprintf(out, size, json ? "[%s, %s, %s]" : "(%s, %s, %s)", a, b, c);
        return;
    }
    case DESC_ENUM: {
        const int v = (int)read_int(at, f->size, true);
        const char *name = name_of(f->names, v);
        if (name != NULL) snprintf(out, size, json ? "\"%s\"" : "%s", name);
        else snprintf(out, size, "%d", v);
        return;
    }
    case DESC_FLAGS:
        flags_text(a, sizeof a, f->names, (Uint64)read_int(at, f->size, false));
        snprintf(out, size, json ? "\"%s\"" : "%s", a);
        return;
    case DESC_TEXT: quoted(out, size, at, f->size); return;
    default: SDL_strlcpy(out, json ? "null" : "?", size); return;
    }
}

/* ---- The walk -------------------------------------------------------------------- */

typedef struct Walk Walk;
struct Walk {
    const char *part;       /* the part asked for ("" for all) */
    size_t      part_len;
    bool        free_slots, setup, cache, skips;   /* shown when not asked for by name */
    bool        paths;      /* the path is built (a fingerprint of the whole needs none: it is much faster without) */
    char        path[PATH_MAX_LEN];
    int         values;     /* values handed on */
    void (*value)(Walk *w, const DescField *f, const void *at);
    void (*note)(Walk *w, const char *text);        /* NULL: no notes */
    void (*slot)(Walk *w, size_t index);            /* NULL: none; a live slot of a flagged pool */
    DumpOut     out;
    bool        first;      /* JSON: no member written yet */
    Uint64      hash;
};

/* How the path now stands to the part asked for. */
typedef enum Reach { REACH_NONE, REACH_ON_THE_WAY, REACH_INSIDE } Reach;

static Reach reach(const Walk *w, size_t len)
{
    if (w->part_len == 0) return REACH_INSIDE;
    const size_t n = SDL_min(len, w->part_len);
    if (SDL_strncmp(w->path, w->part, n) != 0) return REACH_NONE;
    if (len >= w->part_len) {   /* the path is the part, or inside it, when the part ends at a step */
        const char next = w->path[w->part_len];
        return (next == '\0' || next == '.' || next == '[') ? REACH_INSIDE : REACH_NONE;
    }
    const char next = w->part[len];   /* the part goes further: through here if it steps on from here */
    return (next == '.' || next == '[') ? REACH_ON_THE_WAY : REACH_NONE;
}

/* True when the part asked for names this path, or something in it (so a
 * quiet part or a free slot it names is shown). */
static bool named(const Walk *w, Reach r)
{
    return w->part_len > 0 && r != REACH_NONE;
}

/* Appends ".name" (or "name" at the top) or "[i]" to the path at 'len';
 * returns the new length (the old one when it would not fit). */
static size_t step_name(Walk *w, size_t len, const char *name)
{
    if (!w->paths) return len;
    const int n = snprintf(w->path + len, sizeof w->path - len, len == 0 ? "%s" : ".%s", name);
    if (n < 0 || len + (size_t)n >= sizeof w->path) { w->path[len] = '\0'; return len; }
    return len + (size_t)n;
}

static size_t step_index(Walk *w, size_t len, size_t i)
{
    if (!w->paths) return len;
    const int n = snprintf(w->path + len, sizeof w->path - len, "[%zu]", i);
    if (n < 0 || len + (size_t)n >= sizeof w->path) { w->path[len] = '\0'; return len; }
    return len + (size_t)n;
}

static void walk_struct(Walk *w, const DescType *t, const unsigned char *base, size_t len);

/* One element (a value, or a struct walked into) at the path built so far. */
static void walk_element(Walk *w, const DescField *f, const unsigned char *at, size_t len)
{
    if (f->kind == DESC_STRUCT) walk_struct(w, f->type, at, len);
    else {
        w->values++;
        w->value(w, f, at);
    }
}

/* The note for a pool: how many of its slots are live. */
static void pool_note(Walk *w, const DescField *f, const unsigned char *base)
{
    if (w->note == NULL || !(f->flags & (DESC_COUNTED | DESC_FLAGGED))) return;
    size_t live = 0;
    for (size_t i = 0; i < f->count; i++) live += desc_element_live(f, base, i) ? 1 : 0;
    char text[PATH_MAX_LEN + 64];
    snprintf(text, sizeof text, "%s: %zu live of %zu", w->path, live, f->count);
    w->note(w, text);
}

/* An array's elements: the live ones, or every one when free slots are
 * shown or the part names the element. */
static void walk_array(Walk *w, const DescField *f, const unsigned char *base, size_t len, Reach r)
{
    if (r == REACH_INSIDE) pool_note(w, f, base);
    const size_t live = desc_live_count(f, base);   /* elements past it are free (read once: it is the same for each) */
    const size_t shown = (w->free_slots || w->part_len > 0) ? f->count : live;
    for (size_t i = 0; i < shown; i++) {
        const size_t at_len = step_index(w, len, i);
        const Reach er = reach(w, at_len);
        const bool is_live = i < live && (!(f->flags & DESC_FLAGGED) || desc_element_live(f, base, i));
        if (er != REACH_NONE && (is_live || w->free_slots || (named(w, er) && w->part_len >= at_len))) {
            if (w->slot != NULL && (f->flags & DESC_FLAGGED)) w->slot(w, i);
            walk_element(w, f, base + f->offset + i * f->size, at_len);
        }
        w->path[len] = '\0';
    }
}

/* A field left out: a note saying so (when notes are wanted). */
static void left_out(Walk *w, const DescField *f, const char *why)
{
    if (w->note == NULL) return;
    char text[PATH_MAX_LEN + 128];
    snprintf(text, sizeof text, "%s: %s", w->path, why != NULL ? why : f->note);
    w->note(w, text);
}

static void walk_field(Walk *w, const DescField *f, const unsigned char *base, size_t len)
{
    const Reach r = reach(w, len);
    if (r == REACH_NONE) return;
    const bool asked = named(w, r) && w->part_len >= len;   /* the part is this field or inside it */
    if (f->kind == DESC_SKIP) {
        if (w->skips || asked) left_out(w, f, NULL);
        return;
    }
    if ((f->flags & DESC_CACHE) && !w->cache && !asked) {
        if (r == REACH_INSIDE) left_out(w, f, "a cache, made again from other fields (shown when asked for by name)");
        return;
    }
    if ((f->flags & DESC_SETUP) && !w->setup && !asked) {
        if (r == REACH_INSIDE) left_out(w, f, "set up at the start (shown when asked for by name)");
        return;
    }
    if (f->count == 1 && !(f->flags & (DESC_COUNTED | DESC_FLAGGED))) {
        walk_element(w, f, base + f->offset, len);
    } else {
        walk_array(w, f, base, len, r);
    }
}

static void walk_struct(Walk *w, const DescType *t, const unsigned char *base, size_t len)
{
    for (int i = 0; t != NULL && i < t->count; i++) {
        const DescField *f = &t->fields[i];
        const size_t field_len = step_name(w, len, f->name);
        walk_field(w, f, base, field_len);
        w->path[len] = '\0';
    }
}

/* ---- Text and JSON ----------------------------------------------------------------- */

static void text_value(Walk *w, const DescField *f, const void *at)
{
    char value[VALUE_MAX_LEN];
    value_text(value, sizeof value, f, at, false);
    dump_printf(w->out, "%s = %s\n", w->path, value);
}

static void text_note(Walk *w, const char *text)
{
    dump_printf(w->out, "# %s\n", text);
}

static void json_value(Walk *w, const DescField *f, const void *at)
{
    char value[VALUE_MAX_LEN], key[PATH_MAX_LEN + 8];
    value_text(value, sizeof value, f, at, true);
    quoted(key, sizeof key, w->path, sizeof w->path);
    dump_printf(w->out, "%s\n  %s: %s", w->first ? "" : ",", key, value);
    w->first = false;
}

/* A walk with the options' choices of what is shown. */
static void walk_begin(Walk *w, const DumpOptions *o)
{
    SDL_zerop(w);
    w->part = (o != NULL && o->part != NULL) ? o->part : "";
    w->part_len = SDL_strlen(w->part);
    const bool all = o != NULL && o->all;
    w->free_slots = w->setup = w->cache = w->skips = all;
    w->paths = true;
    w->first = true;
}

int dump_write(const DescType *t, const void *obj, const DumpOptions *o, DumpFormat format, DumpOut out)
{
    Walk w;   /* a few hundred bytes on the stack: the path being built, and what is shown */
    walk_begin(&w, o);
    w.out = out;
    if (format == DUMP_JSON) {
        w.value = json_value;
        out.write(out.user, "{", 1);
    } else {
        w.value = text_value;
        w.note = text_note;
    }
    walk_struct(&w, t, obj, 0);
    if (format == DUMP_JSON) out.write(out.user, "\n}\n", 3);
    return w.values;
}

/* ---- The fingerprint ------------------------------------------------------------- */

/* FNV-1a, 64 bits: for each byte, XOR it in, then multiply by the prime. */
static Uint64 fold_bytes(Uint64 h, const void *data, size_t size)
{
    const unsigned char *bytes = data;
    for (size_t i = 0; i < size; i++) {
        h ^= bytes[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

static Uint64 fold_u64(Uint64 h, Uint64 v)
{
    return fold_bytes(h, &v, sizeof v);
}

static void hash_value(Walk *w, const DescField *f, const void *at)
{
    switch (f->kind) {
    case DESC_BOOL: { bool v; SDL_memcpy(&v, at, sizeof v); w->hash = fold_u64(w->hash, v ? 1u : 0u); return; }
    case DESC_INT:
    case DESC_ENUM: w->hash = fold_u64(w->hash, (Uint64)read_int(at, f->size, true)); return;
    case DESC_UINT:
    case DESC_FLAGS: w->hash = fold_u64(w->hash, (Uint64)read_int(at, f->size, false)); return;
    case DESC_FLOAT:
    case DESC_DOUBLE:
    case DESC_VEC3: w->hash = fold_bytes(w->hash, at, f->size); return;   /* the exact bits: a float's bytes are all value */
    case DESC_TEXT: w->hash = fold_bytes(w->hash, at, SDL_strnlen(at, f->size)); w->hash = fold_u64(w->hash, 0); return;
    default: return;
    }
}

static void hash_slot(Walk *w, size_t index)
{
    w->hash = fold_u64(w->hash, (Uint64)index);
}

Uint64 dump_hash(Uint64 h, const DescType *t, const void *obj)
{
    Walk w;
    walk_begin(&w, NULL);
    w.setup = true;   /* the setup parts are hashed; free slots and caches are not */
    w.paths = false;  /* the whole is folded, no part chosen: no path to build */
    w.value = hash_value;
    w.slot = hash_slot;
    w.hash = h;
    walk_struct(&w, t, obj, 0);
    return w.hash;
}
