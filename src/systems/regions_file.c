/* =============================================================================
 * systems/regions_file.c: a region file's head and index, opening and making
 * region files, the pool of open regions and the bitmap of sectors in use
 * (see systems/regions.h for the layout and the crash-safety argument)
 * ============================================================================= */
#include "systems/regions_internal.h"

#include <SDL3/SDL.h>
#include "systems/binfile.h"

static const Uint8 INDEX_MAGIC[4] = { 'P', 'I', 'D', 'X' };
static const Uint8 BLOB_MAGIC[4] = { 'P', 'B', 'L', 'B' };
enum {
    INDEX_HEAD = 32,                     /* an index copy's bytes before its entries */
    ENTRY_BYTES = 16,
    HEAD_EXTRA = 20,                     /* the head's own bytes: rx, rz, side, sector, index sectors */
    INDEX_BYTES = REGION_INDEX_SECTORS * REGION_SECTOR,
};
_Static_assert(INDEX_HEAD + REGION_CHUNKS * ENTRY_BYTES <= INDEX_BYTES, "an index copy does not fit its sectors");

bool regions_path(const Regions *r, int rx, int rz, const char *suffix, char *out, size_t size)
{
    const int n = SDL_snprintf(out, size, "%s/r.%d.%d.region%s", r->folder, rx, rz, suffix);
    return n > 0 && (size_t)n < size;
}

void regions_head_sector(const Regions *r, int rx, int rz, Uint8 *out)
{
    SDL_memset(out, 0, REGION_SECTOR);
    BinHead h;
    bin_head_init(&h, "REGION", REGION_FORMAT, r->game, r->game_version);
    h.extra_len = HEAD_EXTRA;
    bin_put_i32(h.extra, rx);
    bin_put_i32(h.extra + 4, rz);
    bin_put_u32(h.extra + 8, REGION_SIDE);
    bin_put_u32(h.extra + 12, REGION_SECTOR);
    bin_put_u32(h.extra + 16, REGION_INDEX_SECTORS);
    (void)bin_head_write(&h, out);
}

void regions_encode_index(const RegionEntry *entries, Uint64 gen, int copy, Uint8 *out)
{
    SDL_memset(out, 0, INDEX_BYTES);
    Uint8 *e = out + INDEX_HEAD;
    for (int i = 0; i < REGION_CHUNKS; i++, e += ENTRY_BYTES) {
        bin_put_u32(e, entries[i].first);
        bin_put_u32(e + 4, entries[i].sectors);
        bin_put_u64(e + 8, entries[i].gen);
    }
    SDL_memcpy(out, INDEX_MAGIC, 4);
    bin_put_u32(out + 4, (Uint32)copy);
    bin_put_u64(out + 8, gen);
    bin_put_u32(out + 16, REGION_CHUNKS);
    bin_put_u32(out + 20, bin_crc32(0, out + INDEX_HEAD, (size_t)REGION_CHUNKS * ENTRY_BYTES));
    bin_put_u32(out + 28, bin_crc32(0, out, 28));
}

/* Reads index copy 'copy' at 'p': true (a valid copy) with its entries and
 * generation; false for a copy never written (all zeros: '*blank') or
 * damaged. */
static bool decode_index(const Uint8 *p, int copy, RegionEntry *entries, Uint64 *gen, bool *blank)
{
    *blank = true;
    for (int i = 0; i < INDEX_HEAD && *blank; i++) *blank = p[i] == 0;
    if (SDL_memcmp(p, INDEX_MAGIC, 4) != 0 || bin_get_u32(p + 4) != (Uint32)copy || bin_get_u32(p + 16) != REGION_CHUNKS ||
        bin_crc32(0, p, 28) != bin_get_u32(p + 28) ||
        bin_crc32(0, p + INDEX_HEAD, (size_t)REGION_CHUNKS * ENTRY_BYTES) != bin_get_u32(p + 20)) {
        return false;
    }
    *gen = bin_get_u64(p + 8);
    const Uint8 *e = p + INDEX_HEAD;
    for (int i = 0; i < REGION_CHUNKS; i++, e += ENTRY_BYTES) {
        entries[i].first = bin_get_u32(e);
        entries[i].sectors = bin_get_u32(e + 4);
        entries[i].gen = bin_get_u64(e + 8);
    }
    return true;
}

RegionReadStatus regions_check_blob(const Uint8 *p, size_t room, int cx, int cz, Uint64 gen, size_t *stored,
                                    int *method, size_t *raw, Uint32 *version)
{
    if (SDL_memcmp(p, BLOB_MAGIC, 4) != 0 || bin_crc32(0, p, 40) != bin_get_u32(p + 40)) return REGION_READ_DAMAGED;
    if (bin_get_i32(p + 4) != cx || bin_get_i32(p + 8) != cz || bin_get_u64(p + 12) != gen) return REGION_READ_STALE;
    *stored = bin_get_u32(p + 20);
    *raw = bin_get_u32(p + 24);
    *method = p[28];
    *version = bin_get_u32(p + 32);
    if (*stored > room - REGION_BLOB_HEAD || *raw > REGION_BLOB_MAX || *method >= COMPRESS_METHODS) return REGION_READ_DAMAGED;
    if (bin_crc32(0, p + REGION_BLOB_HEAD, *stored) != bin_get_u32(p + 36)) return REGION_READ_DAMAGED;
    return REGION_READ_OK;
}

/* ---- The bitmap of sectors ------------------------------------------------------------ */

static bool sector_in_use(const Region *g, Uint32 s)
{
    return (g->in_use[s >> 6] >> (s & 63u)) & 1u;
}

void regions_mark(Region *g, Uint32 first, Uint32 n, bool in_use)
{
    for (Uint32 s = first; s < first + n; s++) {
        const Uint64 bit = (Uint64)1 << (s & 63u);
        if (in_use) g->in_use[s >> 6] |= bit;
        else g->in_use[s >> 6] &= ~bit;
    }
    if (in_use && first + n > g->end) g->end = first + n;
}

bool regions_alloc(const Region *g, Uint32 n, Uint32 *first)
{
    Uint32 run = 0, start = REGION_DATA_START;
    for (Uint32 s = REGION_DATA_START; s < REGION_SECTORS_MAX; s++) {
        if (s >= g->end) {   /* past every sector in use: all free from here */
            if (run == 0) start = s;
            if ((Uint64)start + n > REGION_SECTORS_MAX) return false;
            *first = start;
            return true;
        }
        if ((s & 63u) == 0 && g->in_use[s >> 6] == ~(Uint64)0) {   /* 64 in use: skip them */
            run = 0;
            s += 63;
            continue;
        }
        if (sector_in_use(g, s)) {
            run = 0;
        } else {
            if (run == 0) start = s;
            if (++run == n) {
                *first = start;
                return true;
            }
        }
    }
    return false;
}

void regions_recount_end(Region *g)
{
    Uint32 end = REGION_DATA_START;
    for (int i = 0; i < REGION_CHUNKS; i++) {
        if (g->work[i].first != 0) end = SDL_max(end, g->work[i].first + g->work[i].sectors);
        if (g->committed[i].first != 0) end = SDL_max(end, g->committed[i].first + g->committed[i].sectors);
    }
    g->end = end;
}

/* ---- Opening a region file --------------------------------------------------------------- */

static Region *refuse(Regions *r, Region *g, const char *text)
{
    savefs_close(&g->file);
    g->refused = true;
    SDL_strlcpy(g->why, text, sizeof g->why);
    r->stats.damaged++;
    SDL_Log("Region %d %d refused: %s", g->rx, g->rz, text);
    return g;
}

/* Checks the head's own bytes: the position and the sizes this build uses. */
static bool head_extra_fits(const BinHead *h, int rx, int rz)
{
    return h->extra_len == HEAD_EXTRA && bin_get_i32(h->extra) == rx && bin_get_i32(h->extra + 4) == rz &&
           bin_get_u32(h->extra + 8) == REGION_SIDE && bin_get_u32(h->extra + 12) == REGION_SECTOR &&
           bin_get_u32(h->extra + 16) == REGION_INDEX_SECTORS;
}

/* Takes the committed index's entries into the pool slot, checking that
 * each lies inside the file's limits and that no two overlap. */
static bool take_entries(Region *g)
{
    SDL_memset(g->in_use, 0, sizeof g->in_use);
    g->end = REGION_DATA_START;
    for (int i = 0; i < REGION_CHUNKS; i++) {
        const RegionEntry e = g->committed[i];
        if (e.first == 0) continue;
        if (e.first < REGION_DATA_START || e.sectors == 0 || (Uint64)e.first + e.sectors > REGION_SECTORS_MAX) return false;
        for (Uint32 s = e.first; s < e.first + e.sectors; s++) {
            if (sector_in_use(g, s)) return false;
        }
        regions_mark(g, e.first, e.sectors, true);
    }
    SDL_memcpy(g->work, g->committed, sizeof g->work);
    return true;
}

/* Reads the head and the two index copies of an existing file into 'g'. */
static Region *load(Regions *r, Region *g, const char *path, SaveWhy *why)
{
    const bool opened = r->writable ? savefs_open(&g->file, path, false, why) : savefs_open_read(&g->file, path, why);
    if (!opened) return NULL;
    g->exists = true;
    Uint64 size = 0;
    if (!savefs_size(&g->file, &size, why)) return NULL;
    if (size < (Uint64)REGION_DATA_START * REGION_SECTOR) return refuse(r, g, "the file is cut short before its index");
    g->file_sectors = (Uint32)SDL_min(size / REGION_SECTOR, (Uint64)REGION_SECTORS_MAX);
    if (!savefs_read_at(&g->file, 0, r->scratch, (size_t)REGION_DATA_START * REGION_SECTOR, why)) return NULL;
    const BinExpect want = { "REGION", REGION_FORMAT, r->game, r->game_version };
    BinHead h;
    size_t head_len = 0;
    SaveWhy inner = { { 0 } };
    if (bin_head_read(r->scratch, REGION_SECTOR, &want, &h, &head_len, &inner) != BIN_OK) return refuse(r, g, inner.text);
    if (!head_extra_fits(&h, g->rx, g->rz)) return refuse(r, g, "the head names another region or other sizes");
    static _Thread_local RegionEntry other[REGION_CHUNKS];   /* the second copy's entries: 16 KB off the stack */
    Uint64 gen0 = 0, gen1 = 0;
    bool blank0 = false, blank1 = false;
    const bool ok0 = decode_index(r->scratch + REGION_SECTOR, 0, g->committed, &gen0, &blank0);
    const bool ok1 = decode_index(r->scratch + (1 + REGION_INDEX_SECTORS) * REGION_SECTOR, 1, other, &gen1, &blank1);
    if (!ok0 && !ok1) return refuse(r, g, "both copies of the index are damaged");
    /* The committed index: the valid copy with the higher generation. */
    g->copy = ok1 && (!ok0 || gen1 > gen0) ? 1 : 0;
    g->gen = g->copy == 1 ? gen1 : gen0;
    if (g->copy == 1) SDL_memcpy(g->committed, other, sizeof other);
    if ((!ok0 && !blank0) || (!ok1 && !blank1)) {
        SDL_Log("Region %d %d: index copy %d is damaged; copy %d (generation %llu) is used", g->rx, g->rz, ok0 ? 1 : 0,
                g->copy, (unsigned long long)g->gen);
        r->stats.damaged++;
    }
    if (!take_entries(g)) return refuse(r, g, "the index is damaged (an entry outside the file or two overlapping)");
    return g;
}

/* Makes region (rx, rz)'s file: the head, index copy 0 empty at generation
 * 0 and copy 1 blank, written whole and renamed into place (a crash leaves
 * no half-made file), then opens it. */
static Region *make_file(Regions *r, Region *g, const char *path, SaveWhy *why)
{
    const size_t bytes = (size_t)REGION_DATA_START * REGION_SECTOR;
    SDL_memset(r->scratch, 0, bytes);
    regions_head_sector(r, g->rx, g->rz, r->scratch);
    SDL_memset(g->committed, 0, sizeof g->committed);
    regions_encode_index(g->committed, 0, 0, r->scratch + REGION_SECTOR);
    if (!savefs_write_whole(path, r->scratch, bytes, false, why)) return NULL;
    r->stats.bytes_on_disk += bytes;
    return load(r, g, path, why);
}

void regions_drop(Region *g)
{
    savefs_close(&g->file);
    g->used = false;
}

/* A pool slot for a region: a free one, or the least recently used one,
 * committed and closed. NULL when that commit failed. */
static Region *free_slot(Regions *r, SaveWhy *why)
{
    Region *oldest = NULL;
    for (int i = 0; i < REGIONS_OPEN_MAX; i++) {
        Region *g = &r->pool[i];
        if (!g->used) return g;
        if (oldest == NULL || g->last_use < oldest->last_use) oldest = g;
    }
    const bool committed = regions_commit_one(r, oldest, why);
    if (oldest->used) regions_drop(oldest);   /* a failed commit dropped it already */
    return committed ? oldest : NULL;
}

Region *regions_get(Regions *r, int rx, int rz, bool create, SaveWhy *why)
{
    char path[SAVE_PATH_MAX];
    if (!regions_path(r, rx, rz, "", path, sizeof path)) {
        savefs_why(why, "the region's path is too long");
        return NULL;
    }
    for (int i = 0; i < REGIONS_OPEN_MAX; i++) {
        Region *g = &r->pool[i];
        if (!g->used || g->rx != rx || g->rz != rz) continue;
        g->last_use = ++r->clock;
        if (!g->exists && create && !g->refused) return make_file(r, g, path, why);
        return g;
    }
    Region *g = free_slot(r, why);
    if (g == NULL) return NULL;
    /* Only the small fields are cleared: the tables are filled before use. */
    g->used = true;
    g->exists = g->refused = g->dirty = false;
    g->rx = rx;
    g->rz = rz;
    g->copy = 0;
    g->gen = 0;
    g->end = REGION_DATA_START;
    g->file_sectors = 0;
    g->file.fd = -1;
    g->why[0] = '\0';
    g->last_use = ++r->clock;
    Region *got = NULL;
    if (savefs_exists(path)) {
        got = load(r, g, path, why);
    } else if (create) {
        got = make_file(r, g, path, why);
    } else {
        SDL_memset(g->committed, 0, sizeof g->committed);
        SDL_memset(g->work, 0, sizeof g->work);
        SDL_memset(g->in_use, 0, sizeof g->in_use);
        got = g;
    }
    if (got == NULL) regions_drop(g);
    return got;
}
