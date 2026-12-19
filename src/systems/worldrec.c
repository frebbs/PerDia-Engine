/* =============================================================================
 * systems/worldrec.c: a World's columns from its description, and the
 * record file written from them (see systems/worldrec.h)
 *
 * An element's bytes in the file, by kind (little-endian, 'size' bytes):
 *   BOOL                  1 byte, 0 or 1
 *   INT, UINT, ENUM,      the number's own bytes ('size' of them: 1, 2, 4
 *   FLAGS                 or 8), the low byte first
 *   FLOAT, DOUBLE         the number's bits as a 4- or 8-byte number
 *   VEC3                  three floats of 4 bytes each
 *   TEXT                  'size' bytes: the text up to its first 0, then 0s
 * ============================================================================= */
#include "systems/worldrec_internal.h"

#include <SDL3/SDL.h>

/* ---- The plan ------------------------------------------------------------------ */

static void plan_add(WorldRecPlan *p, const WorldRecLeaf *l)
{
    if (p->count == p->cap) {
        const int cap = p->cap == 0 ? 64 : p->cap * 2;
        WorldRecLeaf *more = SDL_realloc(p->leaves, (size_t)cap * sizeof *more);
        if (more == NULL) {
            savefs_why(p->why, "out of memory listing the World's fields");
            p->ok = false;
            return;
        }
        p->leaves = more;
        p->cap = cap;
    }
    p->leaves[p->count++] = *l;
}

/* Walks the fields of 't' (at 'offset' in the World, inside arrays of the
 * shape in 'at'), adding a leaf for every plain field. */
static void plan_walk(WorldRecPlan *p, const DescType *t, size_t offset, const WorldRecLeaf *at)
{
    for (int i = 0; i < t->count && p->ok; i++) {
        const DescField *f = &t->fields[i];
        if (f->kind == DESC_SKIP || (f->flags & DESC_CACHE) != 0) continue;
        WorldRecLeaf l = *at;
        const int n = at->path[0] == '\0' ? SDL_snprintf(l.path, sizeof l.path, "%s", f->name)
                                          : SDL_snprintf(l.path, sizeof l.path, "%s.%s", at->path, f->name);
        if (n < 0 || (size_t)n >= sizeof l.path) {
            savefs_why(p->why, "the field %s.%s has a path longer than %d letters", at->path, f->name, WORLDREC_PATH_MAX - 1);
            p->ok = false;
            return;
        }
        if (f->count > 1) {
            if (l.dims == WORLDREC_DIMS_MAX) {
                savefs_why(p->why, "%s sits in more than %d levels of arrays", l.path, WORLDREC_DIMS_MAX);
                p->ok = false;
                return;
            }
            l.len[l.dims] = (Uint32)f->count;
            l.stride[l.dims] = f->size;
            l.dims++;
        }
        if (f->kind == DESC_STRUCT) {
            plan_walk(p, f->type, offset + f->offset, &l);
        } else {
            l.kind = f->kind;
            l.size = f->size;
            l.offset = offset + f->offset;
            plan_add(p, &l);
        }
    }
}

bool worldrec_plan(const DescType *t, WorldRecPlan *p, SaveWhy *why)
{
    SDL_zerop(p);
    p->ok = true;
    p->why = why;
    WorldRecLeaf top;
    SDL_zero(top);
    plan_walk(p, t, 0, &top);
    if (!p->ok) worldrec_plan_free(p);
    return p->ok;
}

void worldrec_plan_free(WorldRecPlan *p)
{
    SDL_free(p->leaves);
    p->leaves = NULL;
    p->count = p->cap = 0;
}

size_t worldrec_elements(int dims, const Uint32 *len)
{
    size_t n = 1;
    for (int d = 0; d < dims; d++) n *= len[d];
    return n;
}

size_t worldrec_element_offset(const WorldRecLeaf *l, int dims, const Uint32 *shape, size_t e)
{
    size_t at = l->offset;
    for (int d = dims - 1; d >= 0; d--) {   /* the last level is the fastest */
        at += (e % shape[d]) * l->stride[d];
        e /= shape[d];
    }
    return at;
}

Uint64 worldrec_mem_get(const void *p, size_t n)
{
    /* Through a number of the right width: its value, whatever the byte order. */
    switch (n) {
    case 1: { Uint8 v; SDL_memcpy(&v, p, 1); return v; }
    case 2: { Uint16 v; SDL_memcpy(&v, p, 2); return v; }
    case 4: { Uint32 v; SDL_memcpy(&v, p, 4); return v; }
    default: { Uint64 v; SDL_memcpy(&v, p, 8); return v; }
    }
}

void worldrec_mem_put(void *p, size_t n, Uint64 v)
{
    switch (n) {
    case 1: { const Uint8 b = (Uint8)v; SDL_memcpy(p, &b, 1); break; }
    case 2: { const Uint16 b = (Uint16)v; SDL_memcpy(p, &b, 2); break; }
    case 4: { const Uint32 b = (Uint32)v; SDL_memcpy(p, &b, 4); break; }
    default: SDL_memcpy(p, &v, 8); break;
    }
}

/* ---- Writing ---------------------------------------------------------------------- */

/* The bytes of the COLS record for a plan: per column, a 2-byte path length,
 * the path, the kind, the levels, the element's size and each level's length. */
static size_t cols_bytes(const WorldRecPlan *p)
{
    size_t n = 4;
    for (int i = 0; i < p->count; i++) n += 2 + SDL_strlen(p->leaves[i].path) + 1 + 1 + 4 + 4 * (size_t)p->leaves[i].dims;
    return n;
}

static size_t vals_bytes(const WorldRecPlan *p)
{
    size_t n = 0;
    for (int i = 0; i < p->count; i++) n += worldrec_elements(p->leaves[i].dims, p->leaves[i].len) * p->leaves[i].size;
    return n;
}

static void put_cols(const WorldRecPlan *p, Uint8 *out)
{
    bin_put_u32(out, (Uint32)p->count);
    Uint8 *w = out + 4;
    for (int i = 0; i < p->count; i++) {
        const WorldRecLeaf *l = &p->leaves[i];
        const size_t n = SDL_strlen(l->path);
        bin_put_u16(w, (Uint32)n);
        SDL_memcpy(w + 2, l->path, n);
        w += 2 + n;
        w[0] = (Uint8)l->kind;
        w[1] = (Uint8)l->dims;
        bin_put_u32(w + 2, (Uint32)l->size);
        w += 6;
        for (int d = 0; d < l->dims; d++, w += 4) bin_put_u32(w, l->len[d]);
    }
}

/* One element of leaf 'l' at 'src' (memory) into 'dst' (the file's form). */
static void put_element(const WorldRecLeaf *l, const Uint8 *src, Uint8 *dst)
{
    switch (l->kind) {
    case DESC_BOOL: {
        bool b;
        SDL_memcpy(&b, src, sizeof b);
        dst[0] = b ? 1u : 0u;
        break;
    }
    case DESC_VEC3:
        for (int k = 0; k < 3; k++) bin_put_u32(dst + 4 * k, (Uint32)worldrec_mem_get(src + 4 * k, 4));
        break;
    case DESC_TEXT: {
        const size_t n = SDL_strnlen((const char *)src, l->size);
        SDL_memcpy(dst, src, n);
        SDL_memset(dst + n, 0, l->size - n);
        break;
    }
    default: {   /* a whole number or a float's bits, 'size' bytes, the low first */
        const Uint64 v = worldrec_mem_get(src, l->size);
        for (size_t k = 0; k < l->size; k++) dst[k] = (Uint8)(v >> (8 * k));
        break;
    }
    }
}

static void put_vals(const WorldRecPlan *p, const Uint8 *obj, Uint8 *out)
{
    for (int i = 0; i < p->count; i++) {
        const WorldRecLeaf *l = &p->leaves[i];
        const size_t n = worldrec_elements(l->dims, l->len);
        for (size_t e = 0; e < n; e++, out += l->size) put_element(l, obj + worldrec_element_offset(l, l->dims, l->len, e), out);
    }
}

size_t worldrec_bound(const DescType *t)
{
    WorldRecPlan p;
    if (!worldrec_plan(t, &p, NULL)) return 0;
    const size_t n = bin_file_bound(2, cols_bytes(&p) + vals_bytes(&p));
    worldrec_plan_free(&p);
    return n;
}

size_t worldrec_encode(const DescType *t, const void *obj, const char *game, Uint32 game_version, Uint8 *out, size_t cap,
                       SaveWhy *why)
{
    WorldRecPlan p;
    if (!worldrec_plan(t, &p, why)) return 0;
    const size_t ncols = cols_bytes(&p), nvals = vals_bytes(&p);
    Uint8 *cols = SDL_malloc(ncols);
    Uint8 *vals = SDL_malloc(nvals > 0 ? nvals : 1);
    CompressState *state = SDL_malloc(sizeof *state);
    size_t len = 0;
    if (cols != NULL && vals != NULL && state != NULL) {
        put_cols(&p, cols);
        put_vals(&p, obj, vals);
        BinHead h;
        bin_head_init(&h, "WORLDREC", WORLDREC_FORMAT, game, game_version);
        h.extra_len = 8;
        bin_put_u64(h.extra, desc_key(t));
        BinWriter w;
        bin_begin(&w, out, cap, &h);
        bin_record(&w, "COLS", cols, ncols, COMPRESS_LZ4, state);
        bin_record(&w, "VALS", vals, nvals, COMPRESS_LZ4, state);
        len = bin_end(&w);
        if (len == 0) savefs_why(why, "the World's record did not fit %zu bytes", cap);
    } else {
        savefs_why(why, "out of memory writing the World's record");
    }
    SDL_free(cols);
    SDL_free(vals);
    SDL_free(state);
    worldrec_plan_free(&p);
    return len;
}

bool worldrec_save(const char *path, const DescType *t, const void *obj, const char *game, Uint32 game_version, SaveWhy *why)
{
    const size_t cap = worldrec_bound(t);
    Uint8 *out = cap > 0 ? SDL_malloc(cap) : NULL;
    if (out == NULL) {
        savefs_why(why, "out of memory writing the World's record");
        return false;
    }
    const size_t len = worldrec_encode(t, obj, game, game_version, out, cap, why);
    const bool ok = len > 0 && savefs_write_whole(path, out, len, true, why);
    SDL_free(out);
    return ok;
}

BinStatus worldrec_load(const char *path, const DescType *t, void *obj, const char *game, Uint32 game_version,
                        WorldRecReport *rep, SaveWhy *why)
{
    const BinExpect want = { "WORLDREC", WORLDREC_FORMAT, game, game_version };
    BinReader r;
    Uint8 *bytes = NULL;
    bool from_backup = false;
    BinStatus s = bin_load(path, WORLDREC_FILE_MAX, &want, &r, &bytes, &from_backup, why);
    if (s == BIN_OK) {
        s = worldrec_decode(t, obj, bytes, r.len, game, game_version, rep, why);
        if (rep != NULL) rep->from_backup = from_backup;
    }
    SDL_free(bytes);
    return s;
}
