/* =============================================================================
 * systems/worldrec_decode.c: a record file's columns read back into a World,
 * by name, all or nothing (see systems/worldrec.h, "LOADING")
 *
 * Two passes over the same code (column()): the first only CHECKS that
 * every column of the file can go into this World (its family of kind, its
 * levels of arrays, its lengths, each value against its new type); only
 * when all of them can does the second pass WRITE them. So a refusal leaves
 * the World exactly as it was.
 * ============================================================================= */
#include "systems/worldrec_internal.h"

#include <SDL3/SDL.h>

/* A column as the file has it; 'vals' points into the unpacked VALS. */
typedef struct FileCol {
    char         path[WORLDREC_PATH_MAX];
    int          kind;
    size_t       size;
    int          dims;
    Uint32       len[WORLDREC_DIMS_MAX];
    const Uint8 *vals;   /* BORROWED */
} FileCol;

/* The families of kind a value may move between. */
typedef enum Family { FAMILY_WHOLE, FAMILY_FLOAT, FAMILY_VEC3, FAMILY_TEXT, FAMILY_NONE } Family;

static Family family_of(int kind)
{
    switch (kind) {
    case DESC_BOOL: case DESC_INT: case DESC_UINT: case DESC_ENUM: case DESC_FLAGS: return FAMILY_WHOLE;
    case DESC_FLOAT: case DESC_DOUBLE: return FAMILY_FLOAT;
    case DESC_VEC3: return FAMILY_VEC3;
    case DESC_TEXT: return FAMILY_TEXT;
    default: return FAMILY_NONE;
    }
}

/* True when 'size' is one a value of 'kind' can have. */
static bool size_fits_kind(int kind, size_t size)
{
    switch (kind) {
    case DESC_BOOL:   return size == 1;
    case DESC_FLOAT:  return size == 4;
    case DESC_DOUBLE: return size == 8;
    case DESC_VEC3:   return size == 12;
    case DESC_TEXT:   return size >= 1 && size <= 65536;
    case DESC_INT: case DESC_UINT: case DESC_ENUM: case DESC_FLAGS: return size == 1 || size == 2 || size == 4 || size == 8;
    default:          return false;
    }
}

static const char *const KIND_NAMES[] = { "bool", "int", "uint", "float", "double", "Vec3", "enum", "flags", "text" };

static const char *kind_name(int kind)
{
    return kind >= 0 && kind < (int)SDL_arraysize(KIND_NAMES) ? KIND_NAMES[kind] : "?";
}

/* Reads the COLS record into an array of FileCol (OWNED by the caller:
 * SDL_free), pointing each at its values in 'vals'. False for a table that
 * does not add up (BIN_DAMAGED: its CRC held, so a bug or a hostile file). */
static bool parse_cols(const Uint8 *c, size_t n, const Uint8 *vals, size_t nvals, FileCol **out, int *count, SaveWhy *why)
{
    *out = NULL;
    *count = 0;
    if (n < 4) return false;
    const Uint32 cols = bin_get_u32(c);
    if (cols > n / 8) return false;   /* each column takes at least 8 bytes */
    FileCol *fc = SDL_calloc(cols > 0 ? cols : 1, sizeof *fc);
    if (fc == NULL) return false;
    size_t at = 4, used = 0;
    for (Uint32 i = 0; i < cols; i++) {
        FileCol *f = &fc[i];
        const size_t plen = at + 2 <= n ? bin_get_u16(c + at) : (size_t)-1;
        if (plen >= WORLDREC_PATH_MAX || at + 2 + plen + 6 > n) goto bad;
        SDL_memcpy(f->path, c + at + 2, plen);
        at += 2 + plen;
        f->kind = c[at];
        f->dims = c[at + 1];
        f->size = bin_get_u32(c + at + 2);
        at += 6;
        if (f->dims > WORLDREC_DIMS_MAX || at + 4 * (size_t)f->dims > n || !size_fits_kind(f->kind, f->size)) goto bad;
        for (int d = 0; d < f->dims; d++, at += 4) f->len[d] = bin_get_u32(c + at);
        const size_t elems = worldrec_elements(f->dims, f->len);
        if (elems > nvals || elems * f->size > nvals - used) goto bad;
        f->vals = vals + used;
        used += elems * f->size;
    }
    if (at != n || used != nvals) goto bad;
    *out = fc;
    *count = (int)cols;
    return true;
bad:
    savefs_why(why, "the table of fields is damaged");
    SDL_free(fc);
    return false;
}

/* A whole number of the file, as its sign and size. */
typedef struct Whole { bool negative; Uint64 size; } Whole;

static Whole read_whole(const FileCol *c, const Uint8 *src)
{
    Uint64 raw = 0;
    for (size_t k = 0; k < c->size; k++) raw |= (Uint64)src[k] << (8 * k);
    const bool is_signed = c->kind == DESC_INT || c->kind == DESC_ENUM;
    if (is_signed && c->size < 8 && (raw >> (8 * c->size - 1)) & 1u) raw |= ~(Uint64)0 << (8 * c->size);   /* sign-extend */
    if (is_signed && (raw >> 63) != 0) return (Whole){ true, (Uint64)0 - raw };
    return (Whole){ false, raw };
}

/* True when 'v' fits the leaf's type; writes it when 'dst' is not NULL. */
static bool put_whole(const WorldRecLeaf *l, Whole v, Uint8 *dst)
{
    bool fits;
    if (l->kind == DESC_BOOL) {
        fits = !v.negative && v.size <= 1;
    } else if (l->kind == DESC_INT || l->kind == DESC_ENUM) {
        const Uint64 top = (Uint64)1 << (8 * l->size - 1);   /* 2^(bits - 1) */
        fits = v.negative ? v.size <= top : v.size < top;
    } else {
        fits = !v.negative && (l->size == 8 || v.size < ((Uint64)1 << (8 * l->size)));
    }
    if (!fits || dst == NULL) return fits;
    if (l->kind == DESC_BOOL) {
        const bool b = v.size != 0;
        SDL_memcpy(dst, &b, sizeof b);
    } else {
        worldrec_mem_put(dst, l->size, v.negative ? (Uint64)0 - v.size : v.size);
    }
    return true;
}

/* One element: checked against the leaf's type, and written when 'dst' is
 * not NULL. */
static bool element(const WorldRecLeaf *l, const FileCol *c, const Uint8 *src, Uint8 *dst)
{
    switch (family_of(l->kind)) {
    case FAMILY_WHOLE:
        return put_whole(l, read_whole(c, src), dst);
    case FAMILY_FLOAT: {
        double d;
        if (c->size == 4) {
            const Uint32 bits = bin_get_u32(src);
            float f;
            SDL_memcpy(&f, &bits, sizeof f);
            d = (double)f;
        } else {
            const Uint64 bits = bin_get_u64(src);
            SDL_memcpy(&d, &bits, sizeof d);
        }
        if (dst != NULL && l->size == 4) {
            const float f = (float)d;
            SDL_memcpy(dst, &f, sizeof f);
        } else if (dst != NULL) {
            SDL_memcpy(dst, &d, sizeof d);
        }
        return true;
    }
    case FAMILY_VEC3:
        for (int k = 0; k < 3 && dst != NULL; k++) worldrec_mem_put(dst + 4 * k, 4, bin_get_u32(src + 4 * k));
        return true;
    case FAMILY_TEXT: {
        const size_t n = SDL_strnlen((const char *)src, c->size);
        if (n >= l->size) return false;
        if (dst != NULL) {
            SDL_memcpy(dst, src, n);
            SDL_memset(dst + n, 0, l->size - n);
        }
        return true;
    }
    default:
        return false;
    }
}

/* A whole column: checked, and written when 'apply'. */
static bool column(const WorldRecLeaf *l, const FileCol *c, Uint8 *obj, bool apply, SaveWhy *why)
{
    if (family_of(l->kind) != family_of(c->kind)) {
        savefs_why(why, "%s was a %s and is now a %s", c->path, kind_name(c->kind), kind_name(l->kind));
        return false;
    }
    if (c->dims != l->dims) {
        savefs_why(why, "%s sat in %d levels of arrays and now sits in %d", c->path, c->dims, l->dims);
        return false;
    }
    for (int d = 0; d < c->dims; d++) {
        if (c->len[d] > l->len[d]) {
            savefs_why(why, "%s: the file holds %u at level %d, the World has room for %u", c->path, (unsigned)c->len[d], d,
                       (unsigned)l->len[d]);
            return false;
        }
    }
    const size_t n = worldrec_elements(c->dims, c->len);
    for (size_t e = 0; e < n; e++) {
        Uint8 *dst = apply ? obj + worldrec_element_offset(l, c->dims, c->len, e) : NULL;
        if (!element(l, c, c->vals + e * c->size, dst)) {
            savefs_why(why, "%s (element %zu): its value does not fit a %s of %zu bytes", c->path, e, kind_name(l->kind), l->size);
            return false;
        }
    }
    return true;
}

/* The leaf of 'p' with the path 'path', or -1. */
static int find_leaf(const WorldRecPlan *p, const char *path)
{
    for (int i = 0; i < p->count; i++) {
        if (SDL_strcmp(p->leaves[i].path, path) == 0) return i;
    }
    return -1;
}

/* Both passes over the file's columns (see the top). */
static BinStatus read_columns(const WorldRecPlan *p, const FileCol *cols, int count, Uint8 *obj, WorldRecReport *rep, SaveWhy *why)
{
    int *leaf_of = SDL_malloc((size_t)(count > 0 ? count : 1) * sizeof *leaf_of);
    if (leaf_of == NULL) return BIN_IO;
    for (int i = 0; i < count; i++) leaf_of[i] = find_leaf(p, cols[i].path);
    BinStatus s = BIN_OK;
    for (int pass = 0; pass < 2 && s == BIN_OK; pass++) {
        for (int i = 0; i < count && s == BIN_OK; i++) {
            if (leaf_of[i] >= 0 && !column(&p->leaves[leaf_of[i]], &cols[i], obj, pass == 1, why)) s = BIN_MISMATCH;
        }
    }
    for (int i = 0; i < count; i++) {
        rep->read += leaf_of[i] >= 0;
        rep->skipped += leaf_of[i] < 0;
    }
    rep->kept = p->count - rep->read;
    SDL_free(leaf_of);
    return s;
}

/* Unpacks a record into a new buffer (OWNED by the caller), or NULL. */
static Uint8 *unpacked(BinReader *r, const char *tag, size_t *len)
{
    BinRecord rec;
    if (!bin_find(r, tag, &rec)) return NULL;
    Uint8 *p = SDL_malloc(rec.raw_len > 0 ? rec.raw_len : 1);
    if (p != NULL && !bin_unpack(&rec, p)) {
        SDL_free(p);
        return NULL;
    }
    *len = rec.raw_len;
    return p;
}

BinStatus worldrec_decode(const DescType *t, void *obj, const Uint8 *bytes, size_t len, const char *game, Uint32 game_version,
                          WorldRecReport *rep, SaveWhy *why)
{
    WorldRecReport own;
    if (rep == NULL) rep = &own;
    SDL_zerop(rep);
    const BinExpect want = { "WORLDREC", WORLDREC_FORMAT, game, game_version };
    BinReader r;
    BinStatus s = bin_verify(&r, bytes, len, &want, why);
    if (s != BIN_OK) return s;
    rep->game_version = r.head.game_version;
    rep->key = r.head.extra_len >= 8 ? bin_get_u64(r.head.extra) : 0;
    size_t ncols = 0, nvals = 0;
    Uint8 *cols = unpacked(&r, "COLS", &ncols);
    Uint8 *vals = unpacked(&r, "VALS", &nvals);
    FileCol *fc = NULL;
    int count = 0;
    WorldRecPlan plan = { 0 };
    if (cols == NULL || vals == NULL) {
        savefs_why(why, "a record (COLS or VALS) is missing or does not unpack");
        s = BIN_DAMAGED;
    } else if (!parse_cols(cols, ncols, vals, nvals, &fc, &count, why)) {
        s = BIN_DAMAGED;
    } else if (!worldrec_plan(t, &plan, why)) {
        s = BIN_MISMATCH;
    } else {
        rep->columns = count;
        s = read_columns(&plan, fc, count, obj, rep, why);
    }
    worldrec_plan_free(&plan);
    SDL_free(fc);
    SDL_free(cols);
    SDL_free(vals);
    return s;
}
