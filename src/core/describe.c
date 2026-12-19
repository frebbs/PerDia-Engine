/* =============================================================================
 * core/describe.c: checking a description against its struct, the live
 * elements of an array, and the core's own descriptions (see describe.h)
 * ============================================================================= */

#include "core/describe.h"

#include <SDL3/SDL.h>
#include "core/difficulty.h"
#include "core/game_mode.h"
#include "core/rng.h"
#include "render/shake.h"

/* ---- The check ---------------------------------------------------------------- */

/* Writes the fault into 'why' (when given) and answers false. */
static bool fault(char *why, size_t size, const DescType *t, const DescField *f, const char *what)
{
    if (why != NULL && size > 0) SDL_snprintf(why, size, "%s.%s: %s", t->name, f != NULL ? f->name : "(end)", what);
    return false;
}

/* The next multiple of 'align' at or after 'at' (align a power of two, or 0: 'at'). */
static size_t align_up(size_t at, size_t align)
{
    return align == 0 ? at : (at + align - 1) / align * align;
}

/* The padding allowed between the end of one field ('end') and a field
 * beginning at 'next' whose elements are aligned to 'align' (0: unknown, a
 * DESC_SKIP): exactly what the alignment asks for, or less than the most any
 * type asks for (8 bytes) when it is unknown. */
static bool padding_only(size_t end, size_t next, size_t align)
{
    if (next < end) return false;
    if (align == 0) return next - end < 8;
    return next == align_up(end, align);
}

/* One field alone: its own sizes, and its live count or flag inside its struct. */
static bool check_field(const DescType *t, const DescField *f, char *why, size_t size)
{
    if (f->count == 0 || f->size == 0) return fault(why, size, t, f, "no bytes");
    if (f->offset + f->size * f->count > t->size) return fault(why, size, t, f, "runs past the struct's end");
    if ((f->flags & DESC_COUNTED) && f->count_at + sizeof(int) > t->size) return fault(why, size, t, f, "its count lies outside the struct");
    if ((f->flags & DESC_FLAGGED) && (f->type == NULL || f->flag_at + sizeof(bool) > f->size)) {
        return fault(why, size, t, f, "its live flag lies outside the element");
    }
    if (f->kind == DESC_STRUCT && (f->type == NULL || f->type->size != f->size)) return fault(why, size, t, f, "its description is of another size");
    if (f->kind == DESC_VEC3 && f->size != sizeof(Vec3)) return fault(why, size, t, f, "a Vec3 of another size");
    if (f->kind == DESC_TEXT && f->count != 1) return fault(why, size, t, f, "text is one char array");
    return true;
}

bool desc_check(const DescType *t, char *why, size_t size)
{
    if (t == NULL || t->fields == NULL || t->count <= 0) {
        if (why != NULL && size > 0) SDL_snprintf(why, size, "%s: no fields", t != NULL ? t->name : "(none)");
        return false;
    }
    size_t end = 0;
    for (int i = 0; i < t->count; i++) {
        const DescField *f = &t->fields[i];
        if (!check_field(t, f, why, size)) return false;
        /* The first field starts the struct (C puts no padding before it). */
        if (i == 0 && f->offset != 0) return fault(why, size, t, f, "the first field is not at the start: one before it is not described");
        if (i > 0 && f->offset < end) return fault(why, size, t, f, "out of order, or overlapping the field before");
        if (!padding_only(end, f->offset, f->align)) return fault(why, size, t, f, "bytes before it that no field covers: a field is not described");
        end = f->offset + f->size * f->count;
        for (int j = 0; j < i; j++) {
            if (SDL_strcmp(t->fields[j].name, f->name) == 0) return fault(why, size, t, f, "described twice");
        }
        if (f->kind == DESC_STRUCT && !desc_check(f->type, why, size)) return false;
    }
    if (!padding_only(end, t->size, t->align)) return fault(why, size, t, NULL, "bytes after the last field that no field covers: a field is not described");
    return true;
}

/* ---- Live elements ------------------------------------------------------------- */

size_t desc_live_count(const DescField *f, const void *base)
{
    if (!(f->flags & DESC_COUNTED)) return f->count;
    int n = 0;
    SDL_memcpy(&n, (const unsigned char *)base + f->count_at, sizeof n);   /* the int at that offset, read as bytes: no cast of an odd pointer */
    return n <= 0 ? 0 : SDL_min((size_t)n, f->count);
}

bool desc_element_live(const DescField *f, const void *base, size_t i)
{
    if (i >= desc_live_count(f, base)) return false;
    if (!(f->flags & DESC_FLAGGED)) return true;
    const unsigned char *element = (const unsigned char *)base + f->offset + i * f->size;
    bool live = false;
    SDL_memcpy(&live, element + f->flag_at, sizeof live);
    return live;
}

const DescField *desc_find(const DescType *t, const char *name)
{
    for (int i = 0; t != NULL && i < t->count; i++) {
        if (SDL_strcmp(t->fields[i].name, name) == 0) return &t->fields[i];
    }
    return NULL;
}

/* ---- The description's own key -------------------------------------------------- */

/* FNV-1a over 'size' bytes. */
static Uint64 key_bytes(Uint64 h, const void *data, size_t size)
{
    const unsigned char *bytes = data;
    for (size_t i = 0; i < size; i++) {
        h ^= bytes[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

static Uint64 key_number(Uint64 h, Uint64 v)
{
    return key_bytes(h, &v, sizeof v);
}

static Uint64 key_type(Uint64 h, const DescType *t)
{
    h = key_bytes(h, t->name, SDL_strlen(t->name) + 1);
    h = key_number(h, t->size);
    for (int i = 0; i < t->count; i++) {
        const DescField *f = &t->fields[i];
        h = key_bytes(h, f->name, SDL_strlen(f->name) + 1);
        const Uint64 numbers[] = { (Uint64)f->kind, (Uint64)f->flags, f->offset, f->size, f->count, f->count_at, f->flag_at };
        for (size_t n = 0; n < SDL_arraysize(numbers); n++) h = key_number(h, numbers[n]);
        if (f->kind == DESC_STRUCT && f->type != NULL) h = key_type(h, f->type);
    }
    return h;
}

Uint64 desc_key(const DescType *t)
{
    return t == NULL ? 0 : key_type(0xcbf29ce484222325ull, t);
}

/* ---- Padding ------------------------------------------------------------------- */

void desc_fill_padding(const DescType *t, void *obj, unsigned char byte)
{
    unsigned char *bytes = obj;   /* the struct as bytes: C lets any object be read and written so */
    size_t end = 0;
    for (int i = 0; i < t->count; i++) {
        const DescField *f = &t->fields[i];
        if (f->offset > end) SDL_memset(bytes + end, byte, f->offset - end);
        if (f->kind == DESC_STRUCT && f->type != NULL) {
            for (size_t e = 0; e < f->count; e++) desc_fill_padding(f->type, bytes + f->offset + e * f->size, byte);
        }
        end = SDL_max(end, f->offset + f->size * f->count);
    }
    if (t->size > end) SDL_memset(bytes + end, byte, t->size - end);
}

/* ---- The core's own types --------------------------------------------------------- */

static const DescField RNG_FIELDS[] = {
    DESC_FIELD(Rng, state),
    DESC_FIELD(Rng, inc),
};
const DescType desc_rng = DESC_TYPE(Rng, RNG_FIELDS);

static const char *const SHAKE_WOBBLE_NAMES[] = { "SHAKE_WOBBLE_SINE", "SHAKE_WOBBLE_LAYERED" };
static const DescNames SHAKE_WOBBLES = DESC_NAMES(SHAKE_WOBBLE_NAMES);
static const DescField SHAKE_FIELDS[] = {
    DESC_FIELD(Shake, trauma),
    DESC_ENUM(Shake, wobble, &SHAKE_WOBBLES),
    DESC_FIELD(Shake, floor_zero),
};
const DescType desc_shake = DESC_TYPE(Shake, SHAKE_FIELDS);

static const char *const GAME_MODE_NAMES[] = { "MODE_CLASSIC", "MODE_ENDLESS", "MODE_DAILY", "MODE_CAMPAIGN" };
_Static_assert(sizeof GAME_MODE_NAMES / sizeof GAME_MODE_NAMES[0] == MODE_COUNT, "a name for every GameMode");
const DescNames desc_game_modes = DESC_NAMES(GAME_MODE_NAMES);

static const char *const DIFFICULTY_NAMES[] = { "DIFFICULTY_EASY", "DIFFICULTY_NORMAL", "DIFFICULTY_HARD", "DIFFICULTY_INSANE" };
_Static_assert(sizeof DIFFICULTY_NAMES / sizeof DIFFICULTY_NAMES[0] == DIFFICULTY_COUNT, "a name for every Difficulty");
const DescNames desc_difficulties = DESC_NAMES(DIFFICULTY_NAMES);
