/* =============================================================================
 * systems/regions.c: the region store's calls (see systems/regions.h):
 * opening it, writing, deleting and reading a chunk's blob, committing
 * ============================================================================= */
#include "systems/regions_internal.h"

#include <SDL3/SDL.h>
#include "systems/binfile.h"

/* The scratch buffer: the largest blob packed at its worst, with its head,
 * in whole sectors; at least a region's head and index. */
static size_t scratch_bytes(void)
{
    const size_t blob = REGION_BLOB_HEAD + compress_bound(REGION_BLOB_MAX);
    const size_t sectors = (blob + REGION_SECTOR - 1) / REGION_SECTOR;
    return SDL_max(sectors, (size_t)REGION_DATA_START) * REGION_SECTOR;
}

const char *regions_read_status_name(RegionReadStatus s)
{
    switch (s) {
    case REGION_READ_OK:        return "ok";
    case REGION_READ_MISSING:   return "missing";
    case REGION_READ_DAMAGED:   return "damaged";
    case REGION_READ_STALE:     return "stale";
    case REGION_READ_TOO_NEW:   return "too new";
    case REGION_READ_TOO_SMALL: return "buffer too small";
    case REGION_READ_REFUSED:   return "region refused";
    case REGION_READ_IO:        return "unreadable";
    }
    return "unknown";
}

/* Adds the size of each region file in the folder to bytes_on_disk
 * (SDL_EnumerateDirectory calls it once a name). */
static SDL_EnumerationResult SDLCALL count_file(void *data, const char *dir, const char *name)
{
    Regions *r = data;
    const size_t n = SDL_strlen(name);
    if (n < 9 || SDL_strncmp(name, "r.", 2) != 0 || SDL_strcmp(name + n - 7, ".region") != 0) return SDL_ENUM_CONTINUE;
    char path[SAVE_PATH_MAX];
    SDL_PathInfo info;
    if (SDL_snprintf(path, sizeof path, "%s%s", dir, name) < (int)sizeof path && SDL_GetPathInfo(path, &info)) {
        r->stats.bytes_on_disk += info.size;
    }
    return SDL_ENUM_CONTINUE;
}

bool regions_open(Regions *r, const char *folder, const char *game, Uint32 game_version, bool writable, SaveWhy *why)
{
    SDL_zerop(r);
    if (SDL_strlcpy(r->folder, folder, sizeof r->folder) >= sizeof r->folder) {
        savefs_why(why, "the folder's path is too long");
        return false;
    }
    if (SDL_strlen(game) > REGION_GAME_MAX) {
        savefs_why(why, "the game's name is longer than %d letters", REGION_GAME_MAX);
        return false;
    }
    SDL_strlcpy(r->game, game, sizeof r->game);
    r->game_version = game_version;
    r->writable = writable;
    if (writable && !savefs_make_dir(folder, why)) return false;
    r->scratch_cap = scratch_bytes();
    r->pool = SDL_calloc(REGIONS_OPEN_MAX, sizeof *r->pool);
    r->scratch = SDL_malloc(r->scratch_cap);
    r->state = SDL_malloc(sizeof *r->state);   /* SDL_malloc aligns for any type */
    if (r->pool == NULL || r->scratch == NULL || r->state == NULL) {
        savefs_why(why, "out of memory for the region store");
        regions_abandon(r);
        return false;
    }
    for (int i = 0; i < REGIONS_OPEN_MAX; i++) r->pool[i].file.fd = -1;
    (void)SDL_EnumerateDirectory(folder, count_file, r);   /* a folder not there yet holds nothing */
    r->made = true;
    return true;
}

void regions_abandon(Regions *r)
{
    if (r->pool != NULL) {
        for (int i = 0; i < REGIONS_OPEN_MAX; i++) {
            if (r->pool[i].used) regions_drop(&r->pool[i]);
        }
    }
    SDL_free(r->pool);
    SDL_free(r->scratch);
    SDL_free(r->state);
    SDL_zerop(r);
}

void regions_close(Regions *r)
{
    if (!r->made) return;
    SaveWhy why = { { 0 } };
    if (!regions_commit(r, &why)) SDL_Log("Region store %s: the last commit failed: %s", r->folder, why.text);
    regions_abandon(r);
}

/* The region holding chunk (cx, cz), ready to be written. */
static Region *region_to_write(Regions *r, int cx, int cz, SaveWhy *why)
{
    if (!r->made || !r->writable) {
        savefs_why(why, "the region store is %s", r->made ? "read-only" : "not open");
        return NULL;
    }
    Region *g = regions_get(r, regions_region_of(cx), regions_region_of(cz), true, why);
    if (g != NULL && g->refused) {
        savefs_why(why, "region %d %d is refused: %s", g->rx, g->rz, g->why);
        return NULL;
    }
    return g;
}

/* Sets entry 'i' of the region's working index to 'e'. The blob it named
 * before is freed at once if no commit has named it (it was written since
 * the last commit); otherwise its sectors stay taken until the next commit
 * (regions.h, "HOW A CRASH ...", rule 3). */
static void replace_entry(Region *g, int i, RegionEntry e)
{
    const RegionEntry old = g->work[i];
    const RegionEntry kept = g->committed[i];
    if (old.first != 0 && (old.first != kept.first || old.gen != kept.gen)) regions_mark(g, old.first, old.sectors, false);
    g->work[i] = e;
    g->dirty = true;
}

/* Packs the blob with its 44-byte head into r->scratch, padded with zeros to
 * whole sectors; returns the sectors. */
static Uint32 pack_blob(Regions *r, int cx, int cz, Uint64 gen, const void *blob, size_t len, size_t *stored_out)
{
    Uint8 *h = r->scratch;
    CompressMethod used = COMPRESS_STORED;
    const size_t stored = compress_pack(COMPRESS_LZ4, r->state, blob, len, h + REGION_BLOB_HEAD,
                                        r->scratch_cap - REGION_BLOB_HEAD, &used);
    SDL_memcpy(h, "PBLB", 4);
    bin_put_i32(h + 4, cx);
    bin_put_i32(h + 8, cz);
    bin_put_u64(h + 12, gen);
    bin_put_u32(h + 20, (Uint32)stored);
    bin_put_u32(h + 24, (Uint32)len);
    h[28] = (Uint8)used;
    h[29] = h[30] = h[31] = 0;
    bin_put_u32(h + 32, r->game_version);
    bin_put_u32(h + 36, bin_crc32(0, h + REGION_BLOB_HEAD, stored));
    bin_put_u32(h + 40, bin_crc32(0, h, 40));
    const size_t bytes = REGION_BLOB_HEAD + stored;
    const Uint32 sectors = (Uint32)((bytes + REGION_SECTOR - 1) / REGION_SECTOR);
    SDL_memset(h + bytes, 0, (size_t)sectors * REGION_SECTOR - bytes);
    *stored_out = stored;
    return sectors;
}

bool regions_write(Regions *r, int cx, int cz, const void *blob, size_t len, SaveWhy *why)
{
    if (len > REGION_BLOB_MAX) {
        savefs_why(why, "a blob of %zu bytes is more than the %d a chunk may hold", len, REGION_BLOB_MAX);
        return false;
    }
    Region *g = region_to_write(r, cx, cz, why);
    if (g == NULL) return false;
    const Uint64 gen = g->gen + 1;   /* the commit that will name it */
    size_t stored = 0;
    const Uint32 sectors = pack_blob(r, cx, cz, gen, blob, len, &stored);
    Uint32 first = 0;
    if (!regions_alloc(g, sectors, &first)) {
        savefs_why(why, "region %d %d is full (%d sectors): compact it", g->rx, g->rz, REGION_SECTORS_MAX);
        return false;
    }
    if (!savefs_write_at(&g->file, (Uint64)first * REGION_SECTOR, r->scratch, (size_t)sectors * REGION_SECTOR, why)) {
        return false;   /* the sectors were never taken: nothing names them */
    }
    regions_mark(g, first, sectors, true);
    replace_entry(g, regions_slot_of(cx, cz), (RegionEntry){ first, sectors, gen });
    if (first + sectors > g->file_sectors) {
        r->stats.bytes_on_disk += (Uint64)(first + sectors - g->file_sectors) * REGION_SECTOR;
        g->file_sectors = first + sectors;
    }
    r->stats.written++;
    r->stats.raw_written += len;
    r->stats.stored_written += stored;
    return true;
}

bool regions_delete(Regions *r, int cx, int cz, SaveWhy *why)
{
    if (!r->made || !r->writable) {
        savefs_why(why, "the region store is %s", r->made ? "read-only" : "not open");
        return false;
    }
    Region *g = regions_get(r, regions_region_of(cx), regions_region_of(cz), false, why);
    if (g == NULL) return false;
    if (g->refused) {
        savefs_why(why, "region %d %d is refused: %s", g->rx, g->rz, g->why);
        return false;
    }
    const int i = regions_slot_of(cx, cz);
    if (!g->exists || g->work[i].first == 0) return true;   /* nothing there */
    replace_entry(g, i, (RegionEntry){ 0, 0, 0 });
    r->stats.deleted++;
    return true;
}

/* Reads the entry's sectors and unpacks them into 'dst'. */
static RegionRead read_entry(Regions *r, Region *g, int cx, int cz, RegionEntry e, void *dst, size_t cap, SaveWhy *why)
{
    RegionRead got = { REGION_READ_IO, 0, 0, 0 };
    const size_t room = (size_t)e.sectors * REGION_SECTOR;
    if (room > r->scratch_cap) {
        got.status = REGION_READ_DAMAGED;
        savefs_why(why, "chunk %d %d: its entry names %u sectors", cx, cz, (unsigned)e.sectors);
        return got;
    }
    SaveWhy io = { { 0 } };
    if (!savefs_read_at(&g->file, (Uint64)e.first * REGION_SECTOR, r->scratch, room, &io)) {
        got.status = SDL_strstr(io.text, "cut short") != NULL ? REGION_READ_DAMAGED : REGION_READ_IO;
        savefs_why(why, "chunk %d %d: %s", cx, cz, io.text);
        return got;
    }
    size_t stored = 0;
    got.status = regions_check_blob(r->scratch, room, cx, cz, e.gen, &stored, &got.method, &got.len, &got.version);
    if (got.status != REGION_READ_OK) {
        savefs_why(why, "chunk %d %d: its blob is %s", cx, cz, regions_read_status_name(got.status));
        return got;
    }
    if (got.version > r->game_version) {
        got.status = REGION_READ_TOO_NEW;
        savefs_why(why, "chunk %d %d: written by version %u of the game, newer than %u", cx, cz, (unsigned)got.version,
                   (unsigned)r->game_version);
    } else if (got.len > cap) {
        got.status = REGION_READ_TOO_SMALL;
        savefs_why(why, "chunk %d %d: %zu bytes, the buffer holds %zu", cx, cz, got.len, cap);
    } else if (!compress_unpack(got.method, r->scratch + REGION_BLOB_HEAD, stored, dst, got.len)) {
        got.status = REGION_READ_DAMAGED;
        savefs_why(why, "chunk %d %d: its bytes do not unpack", cx, cz);
    }
    return got;
}

RegionRead regions_read(Regions *r, int cx, int cz, void *dst, size_t cap, SaveWhy *why)
{
    RegionRead got = { REGION_READ_IO, 0, 0, 0 };
    if (!r->made) {
        savefs_why(why, "the region store is not open");
        return got;
    }
    Region *g = regions_get(r, regions_region_of(cx), regions_region_of(cz), false, why);
    if (g == NULL) return got;
    if (g->refused) {
        got.status = REGION_READ_REFUSED;
        savefs_why(why, "region %d %d is refused: %s", g->rx, g->rz, g->why);
        return got;
    }
    const RegionEntry e = g->work[regions_slot_of(cx, cz)];
    if (!g->exists || e.first == 0) {
        got.status = REGION_READ_MISSING;
        return got;
    }
    got = read_entry(r, g, cx, cz, e, dst, cap, why);
    if (got.status == REGION_READ_OK) r->stats.read++;
    if (got.status == REGION_READ_DAMAGED || got.status == REGION_READ_STALE) r->stats.damaged++;
    return got;
}

bool regions_commit_one(Regions *r, Region *g, SaveWhy *why)
{
    if (!g->used || !g->dirty) return true;
    const int copy = 1 - g->copy;
    regions_encode_index(g->work, g->gen + 1, copy, r->scratch);
    const Uint64 at = (Uint64)(1 + copy * REGION_INDEX_SECTORS) * REGION_SECTOR;
    /* The blobs onto the disk, then the index that names them, then that
     * onto the disk: the order the crash-safety rests on. */
    if (!savefs_sync(&g->file, why) ||
        !savefs_write_at(&g->file, at, r->scratch, (size_t)REGION_INDEX_SECTORS * REGION_SECTOR, why) ||
        !savefs_sync(&g->file, why)) {
        SDL_Log("Region %d %d: commit failed (%s); its writes since generation %llu are lost", g->rx, g->rz,
                why != NULL ? why->text : "", (unsigned long long)g->gen);
        regions_drop(g);   /* read again from the disk when next asked for */
        return false;
    }
    /* Committed: the blobs the old index named and the new does not are free. */
    for (int i = 0; i < REGION_CHUNKS; i++) {
        const RegionEntry old = g->committed[i], now = g->work[i];
        if (old.first != 0 && (old.first != now.first || old.gen != now.gen)) regions_mark(g, old.first, old.sectors, false);
    }
    SDL_memcpy(g->committed, g->work, sizeof g->committed);
    g->gen++;
    g->copy = copy;
    g->dirty = false;
    regions_recount_end(g);
    r->stats.commits++;
    return true;
}

bool regions_commit(Regions *r, SaveWhy *why)
{
    if (!r->made) return true;
    bool ok = true;
    for (int i = 0; i < REGIONS_OPEN_MAX; i++) ok &= regions_commit_one(r, &r->pool[i], why);
    return ok;
}

RegionsStats regions_stats(const Regions *r)
{
    return r->stats;
}
