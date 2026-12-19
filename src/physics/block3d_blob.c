/* =============================================================================
 * physics/block3d_blob.c: a column written to bytes and read back
 *
 * The layout is in block3d_blob.h. Every number is written a byte at a time,
 * lowest byte first (little-endian), so the bytes do not depend on the
 * machine's own order; nothing is written with memcpy of a struct (whose
 * padding and byte order are the compiler's).
 *
 * WRITING: each section is unpacked (from a draft it is already cells),
 * encoded canonically (b3_encode: block3d_section.c) and written. READING
 * decodes each section back into the same B3Encoded, checking as it goes
 * that it is canonical (the fewest bits, the palette in order of first use,
 * no value twice, every index inside it), so its sections are taken into the
 * grid's pages as they are, with no second encoding. (A section at 16 bits
 * is not checked for having more than 256 values: one with fewer is still
 * safe and hashed, and is written canonically when saved again.)
 *
 * Ownership: reads and writes only the bytes and the grid it is given; the
 * scratch (a section's cells, an encoding) is on the stack of one call.
 * ============================================================================= */

#include "physics/block3d_blob.h"
#include "physics/block3d_internal.h"

#include <SDL3/SDL_stdinc.h>

/* ---- Bytes, lowest first ---------------------------------------------------------- */

static void put16(Uint8 *p, Uint32 v) { p[0] = (Uint8)v; p[1] = (Uint8)(v >> 8); }
static void put32(Uint8 *p, Uint32 v) { put16(p, v & 0xFFFFu); put16(p + 2, v >> 16); }
static void put64(Uint8 *p, Uint64 v) { put32(p, (Uint32)v); put32(p + 4, (Uint32)(v >> 32)); }
static Uint32 get16(const Uint8 *p) { return (Uint32)p[0] | ((Uint32)p[1] << 8); }
static Uint32 get32(const Uint8 *p) { return get16(p) | (get16(p + 2) << 16); }
static Uint64 get64(const Uint8 *p) { return (Uint64)get32(p) | ((Uint64)get32(p + 4) << 32); }

/* The bytes a section encoded at 'e' takes. */
static size_t section_bytes(const B3Encoded *e)
{
    return 4u + 2u * e->count + 4u * b3_words(e->bits);
}

/* Writes one encoded section at 'p' (room checked by the caller). */
static size_t put_section(Uint8 *p, const B3Encoded *e)
{
    p[0] = (Uint8)e->bits;
    p[1] = 0;
    put16(p + 2, e->count);
    size_t at = 4;
    for (Uint32 k = 0; k < e->count; k++, at += 2) put16(p + at, e->palette[k]);
    for (Uint32 k = 0; k < b3_words(e->bits); k++, at += 4) put32(p + at, e->words[k]);
    return at;
}

/* The header's check: the column's hash mixed with where and what it is,
 * so a damaged position, height or flag is found as surely as a damaged cell. */
static Uint64 check_of(Uint64 hash, Sint32 cx, Sint32 cz, Sint32 y_min, Uint32 sections, Uint32 flags)
{
    const Uint64 shape = ((Uint64)(Uint32)y_min << 32) | ((Uint64)sections << 16) | flags;
    return b3_mix(hash + b3_column_share(cx, cz, 0) + b3_mix(shape ^ 0x452821E638D01377ull));
}

static void put_header(Uint8 *p, Sint32 cx, Sint32 cz, Sint32 y_min, Uint32 sections, Uint32 flags, Uint32 bytes, Uint64 hash)
{
    SDL_memcpy(p, BLOCK3_BLOB_MAGIC, 4);
    put16(p + 4, BLOCK3_BLOB_VERSION);
    put16(p + 6, BLOCK3_BLOB_HEADER);
    put32(p + 8, (Uint32)cx);
    put32(p + 12, (Uint32)cz);
    put32(p + 16, (Uint32)y_min);
    put16(p + 20, sections);
    put16(p + 22, flags);
    put32(p + 24, bytes);
    put32(p + 28, 0);
    put64(p + 32, check_of(hash, cx, cz, y_min, sections, flags));
}

/* Writes the sections given as cells, one at a time from 'cells_of'. */
typedef void (*CellsOf)(const void *from, Uint32 sy, Block3Cell out[BLOCK3_SECTION_CELLS]);

static size_t write_blob(const void *from, CellsOf cells_of, Sint32 cx, Sint32 cz, Sint32 y_min, Uint32 sections, Uint32 flags,
                         Uint8 *out, size_t cap)
{
    if (cap < BLOCK3_BLOB_HEADER) return 0;
    size_t at = BLOCK3_BLOB_HEADER;
    Uint64 hash = 0;
    Block3Cell cells[BLOCK3_SECTION_CELLS];
    B3Encoded e;
    for (Uint32 sy = 0; sy < sections; sy++) {
        cells_of(from, sy, cells);
        b3_encode(cells, &e);
        if (at + section_bytes(&e) > cap) return 0;
        at += put_section(out + at, &e);
        hash += b3_section_share(sy, e.hash);
    }
    put_header(out, cx, cz, y_min, sections, flags, (Uint32)at, hash);
    return at;
}

static void draft_cells(const void *from, Uint32 sy, Block3Cell out[BLOCK3_SECTION_CELLS])
{
    SDL_memcpy(out, ((const Block3Draft *)from)->cell[sy], sizeof(Block3Cell) * BLOCK3_SECTION_CELLS);
}

size_t block3_draft_pack(const Block3Draft *d, bool edited, Uint8 *out, size_t cap)
{
    if (d->sections < 1 || d->sections > BLOCK3_MAX_SECTIONS) return 0;
    return write_blob(d, draft_cells, d->cx, d->cz, d->y_min, d->sections, edited ? BLOCK3_EDITED : 0u, out, cap);
}

/* A column of a grid, for write_blob. */
typedef struct GridColumn {
    const Block3Grid *g;
    Uint32 slot;
} GridColumn;

static void grid_cells(const void *from, Uint32 sy, Block3Cell out[BLOCK3_SECTION_CELLS])
{
    const GridColumn *c = from;
    b3_read(c->g, b3_csection_at(c->g, c->slot, sy), out);
}

size_t block3_column_save_slot(const Block3Grid *g, Uint32 slot, Uint8 *out, size_t cap)
{
    const Block3Column *col = block3_column(g, slot);
    if (col == NULL) return 0;
    const GridColumn c = { g, slot };
    return write_blob(&c, grid_cells, col->cx, col->cz, g->cfg.y_min, g->cfg.sections, col->flags & BLOCK3_EDITED, out, cap);
}

size_t block3_column_save(const Block3Grid *g, Sint32 cx, Sint32 cz, Uint8 *out, size_t cap)
{
    const Sint32 slot = block3_find(g, cx, cz);
    return slot < 0 ? 0 : block3_column_save_slot(g, (Uint32)slot, out, cap);
}

/* ---- Reading ------------------------------------------------------------------------ */

/* The fewest bits for n palette entries, as the encoder chooses them. */
static Uint32 fewest_bits(Uint32 n)
{
    return n <= 1 ? 0 : n <= 2 ? 1 : n <= 4 ? 2 : n <= 16 ? 4 : 8;
}

/* Reads one section at 'p' ('left' bytes there) into 'e', checking it is
 * canonical; the bytes it took, or 0 when it is not whole. */
static size_t get_section(const Uint8 *p, size_t left, B3Encoded *e)
{
    if (left < 4) return 0;
    const Uint32 bits = p[0], n = get16(p + 2);
    if (p[1] != 0) return 0;
    if (bits == 16 ? n != 0 : (n < 1 || n > 256 || fewest_bits(n) != bits)) return 0;
    e->bits = bits;
    e->count = n;
    e->reserved = 0;
    const size_t need = 4u + 2u * n + 4u * b3_words(bits);
    if (left < need) return 0;
    SDL_memset(e->palette, 0, sizeof e->palette);
    SDL_memset(e->uses, 0, sizeof e->uses);
    for (Uint32 k = 0; k < n; k++) {
        e->palette[k] = (Block3Cell)get16(p + 4 + 2 * k);
        for (Uint32 j = 0; j < k; j++) if (e->palette[j] == e->palette[k]) return 0;   /* a value twice */
    }
    const Uint8 *w = p + 4 + 2 * n;
    for (Uint32 k = 0; k < b3_words(bits); k++) e->words[k] = get32(w + 4 * k);
    Uint32 filled = 0;
    if (bits == 0) {
        e->uses[0] = BLOCK3_SECTION_CELLS;
        filled = e->palette[0] != 0 ? BLOCK3_SECTION_CELLS : 0;
    } else {
        const Uint32 mask = (1u << bits) - 1u;
        Uint32 seen = 0;   /* entries met so far: the next new one must be entry 'seen' (order of first use) */
        for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) {
            const Uint32 bit = i * bits;
            const Uint32 v = (e->words[bit >> 5] >> (bit & 31u)) & mask;
            if (bits == 16) { filled += v != 0; continue; }
            if (v >= n || v > seen) return 0;
            if (v == seen) seen++;
            e->uses[v]++;
            filled += e->palette[v] != 0;
        }
        if (bits != 16 && seen != n) return 0;   /* an entry no cell uses */
    }
    e->filled = filled;
    e->hash = 0;
    return need;
}

/* block3_blob_check, keeping each section's hash in 'hashes' (so a load
 * need not add the cells up a second time). */
static Block3Load check_blob(const Uint8 *blob, size_t size, Block3BlobInfo *info, Uint64 hashes[BLOCK3_MAX_SECTIONS])
{
    if (blob == NULL || size < BLOCK3_BLOB_HEADER || SDL_memcmp(blob, BLOCK3_BLOB_MAGIC, 4) != 0) return BLOCK3_BAD_BLOB;
    if (get16(blob + 4) != BLOCK3_BLOB_VERSION) return BLOCK3_WRONG_VERSION;
    const Uint32 sections = get16(blob + 20), flags = get16(blob + 22);
    if (get16(blob + 6) != BLOCK3_BLOB_HEADER || get32(blob + 24) != size || get32(blob + 28) != 0 || sections < 1 ||
        sections > BLOCK3_MAX_SECTIONS || (flags & ~(Uint32)BLOCK3_EDITED) != 0) {
        return BLOCK3_BAD_BLOB;
    }
    size_t at = BLOCK3_BLOB_HEADER;
    Uint64 hash = 0;
    Uint32 pages = 0;
    B3Encoded e;
    for (Uint32 sy = 0; sy < sections; sy++) {
        const size_t took = get_section(blob + at, size - at, &e);
        if (took == 0) return BLOCK3_BAD_BLOB;
        at += took;
        hashes[sy] = b3_encoded_hash(&e);
        hash += b3_section_share(sy, hashes[sy]);
        pages += block3_section_pages(e.bits);
    }
    const Sint32 cx = (Sint32)get32(blob + 8), cz = (Sint32)get32(blob + 12), y_min = (Sint32)get32(blob + 16);
    if (at != size || check_of(hash, cx, cz, y_min, sections, flags) != get64(blob + 32)) return BLOCK3_BAD_BLOB;
    if (info != NULL) {
        info->cx = cx;
        info->cz = cz;
        info->y_min = y_min;
        info->sections = sections;
        info->flags = flags;
        info->bytes = (Uint32)size;
        info->pages = pages;
        info->reserved = 0;
        info->hash = hash;
    }
    return BLOCK3_LOADED;
}

Block3Load block3_blob_check(const Uint8 *blob, size_t size, Block3BlobInfo *info)
{
    Uint64 hashes[BLOCK3_MAX_SECTIONS];
    return check_blob(blob, size, info, hashes);
}

Block3Load block3_column_load(Block3Grid *g, const Uint8 *blob, size_t size)
{
    Block3BlobInfo info;
    Uint64 hashes[BLOCK3_MAX_SECTIONS];
    const Block3Load ok = check_blob(blob, size, &info, hashes);
    if (ok != BLOCK3_LOADED) return ok;
    if (info.y_min != g->cfg.y_min || info.sections != g->cfg.sections) return BLOCK3_WRONG_SHAPE;
    if (info.cx < BLOCK3_COLUMN_MIN || info.cx > BLOCK3_COLUMN_MAX || info.cz < BLOCK3_COLUMN_MIN || info.cz > BLOCK3_COLUMN_MAX) return BLOCK3_OUT_OF_RANGE;
    if (block3_find(g, info.cx, info.cz) >= 0) return BLOCK3_ALREADY_LOADED;
    if (info.pages > g->pages_free) {
        g->refused_columns++;
        return BLOCK3_NO_ROOM;
    }
    const Sint32 slot = b3_column_take(g, info.cx, info.cz);
    if (slot < 0) {
        g->refused_columns++;
        return BLOCK3_NO_ROOM;
    }
    size_t at = BLOCK3_BLOB_HEADER;
    B3Encoded e;
    for (Uint32 sy = 0; sy < info.sections; sy++) {
        at += get_section(blob + at, size - at, &e);   /* checked whole above */
        e.hash = hashes[sy];
        Block3Section *s = b3_section_at(g, (Uint32)slot, sy);
        if (e.bits == 0) b3_uniform(g, s, e.palette[0]);
        else (void)b3_adopt(g, s, &e);                  /* the pages were counted above */
    }
    b3_column_loaded(g, (Uint32)slot, (info.flags & BLOCK3_EDITED) != 0);
    return BLOCK3_LOADED;
}

/* ---- A blob checked on a job, loaded without a second look ------------------------- */

Block3Load block3_blob_check_seen(const Uint8 *blob, size_t size, Block3BlobSeen *seen)
{
    SDL_zerop(seen);
    const Block3Load ok = check_blob(blob, size, &seen->info, seen->hash);
    if (ok != BLOCK3_LOADED) return ok;
    seen->check = get64(blob + 32);
    size_t at = BLOCK3_BLOB_HEADER;
    B3Encoded e;
    for (Uint32 sy = 0; sy < seen->info.sections; sy++) {   /* a second pass for the counts (checked whole above) */
        at += get_section(blob + at, size - at, &e);
        seen->filled[sy] = (Uint16)SDL_min(e.filled, 0xFFFFu);
        if (e.bits >= 1 && e.bits <= 4) SDL_memcpy(seen->uses[sy], e.uses, sizeof seen->uses[sy]);
    }
    return BLOCK3_LOADED;
}

/* One section of a blob already checked, into 'e' without the per-cell
 * checks: the palette and words read, the counts taken from 'seen' (at 8
 * bits counted here). The bytes it took. */
static size_t get_section_seen(const Uint8 *p, const Block3BlobSeen *seen, Uint32 sy, B3Encoded *e)
{
    const Uint32 bits = p[0], n = get16(p + 2);
    e->bits = bits;
    e->count = n;
    e->reserved = 0;
    e->hash = seen->hash[sy];
    SDL_memset(e->palette, 0, sizeof e->palette);   /* entries past the palette are 0, as get_section leaves them */
    for (Uint32 k = 0; k < n; k++) e->palette[k] = (Block3Cell)get16(p + 4 + 2 * k);
    const Uint8 *w = p + 4 + 2 * n;
    for (Uint32 k = 0; k < b3_words(bits); k++) e->words[k] = get32(w + 4 * k);
    SDL_memset(e->uses, 0, sizeof e->uses);   /* as get_section leaves them: 0 past the palette, and at 16 bits */
    if (bits == 0) {
        e->uses[0] = BLOCK3_SECTION_CELLS;
    } else if (bits <= 4) {
        SDL_memcpy(e->uses, seen->uses[sy], sizeof seen->uses[sy]);
    } else if (bits == 8) {
        for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) e->uses[(e->words[i >> 2] >> ((i & 3u) * 8u)) & 255u]++;
    }
    e->filled = bits == 0 ? (e->palette[0] != 0 ? BLOCK3_SECTION_CELLS : 0u) : seen->filled[sy];
    return 4u + 2u * n + 4u * b3_words(bits);
}

Block3Load block3_column_load_seen(Block3Grid *g, const Uint8 *blob, size_t size, const Block3BlobSeen *seen)
{
    const Block3BlobInfo *info = &seen->info;
    if (blob == NULL || size < BLOCK3_BLOB_HEADER || size != info->bytes || get32(blob + 24) != size ||
        get64(blob + 32) != seen->check || SDL_memcmp(blob, BLOCK3_BLOB_MAGIC, 4) != 0) {
        return block3_column_load(g, blob, size);   /* not the blob that was checked: the slow, safe way */
    }
    if (info->y_min != g->cfg.y_min || info->sections != g->cfg.sections) return BLOCK3_WRONG_SHAPE;
    if (info->cx < BLOCK3_COLUMN_MIN || info->cx > BLOCK3_COLUMN_MAX || info->cz < BLOCK3_COLUMN_MIN || info->cz > BLOCK3_COLUMN_MAX) return BLOCK3_OUT_OF_RANGE;
    if (block3_find(g, info->cx, info->cz) >= 0) return BLOCK3_ALREADY_LOADED;
    const Sint32 slot = info->pages > g->pages_free ? -1 : b3_column_take(g, info->cx, info->cz);
    if (slot < 0) {
        g->refused_columns++;
        return BLOCK3_NO_ROOM;
    }
    size_t at = BLOCK3_BLOB_HEADER;
    static B3Encoded e;   /* 9 KB: main thread only, as every load */
    for (Uint32 sy = 0; sy < info->sections; sy++) {
        at += get_section_seen(blob + at, seen, sy, &e);
        Block3Section *s = b3_section_at(g, (Uint32)slot, sy);
        if (e.bits == 0) b3_uniform(g, s, e.palette[0]);
        else (void)b3_adopt(g, s, &e);   /* the pages were counted above */
    }
    b3_column_loaded(g, (Uint32)slot, (info->flags & BLOCK3_EDITED) != 0);
    return BLOCK3_LOADED;
}
