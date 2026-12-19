/* =============================================================================
 * systems/regions_compact.c: what the region store holds, listed, and a
 * fragmented region rewritten tightly (see systems/regions.h)
 *
 * COMPACTION writes a NEW file beside the old ("<name>.tmp"): the head, the
 * index (copy 0, the generation one past the old one's; copy 1 blank) and
 * every committed blob that checks out, one after another from the first
 * blob sector; syncs it; renames it over the old file and syncs the folder.
 * Until that rename the old file is untouched, and the rename replaces it
 * in one step, so a crash anywhere leaves the old region or the new, whole.
 * Blobs keep their bytes and their generations; the new index names them
 * at their new places.
 * ============================================================================= */
#include "systems/regions_internal.h"

#include <SDL3/SDL.h>

/* Reads "r.<x>.<z>.region" into (x, z); false for any other name. */
static bool region_name(const char *name, int *rx, int *rz)
{
    if (SDL_strncmp(name, "r.", 2) != 0) return false;
    char *end = NULL;
    const long x = SDL_strtol(name + 2, &end, 10);
    if (end == name + 2 || *end != '.') return false;
    const char *zs = end + 1;
    const long z = SDL_strtol(zs, &end, 10);
    if (end == zs || SDL_strcmp(end, ".region") != 0) return false;
    if (x < SDL_MIN_SINT32 || x > SDL_MAX_SINT32 || z < SDL_MIN_SINT32 || z > SDL_MAX_SINT32) return false;
    *rx = (int)x;
    *rz = (int)z;
    return true;
}

/* What a walk over the folder's region files carries: the list asked for,
 * or (to compact) the regions found, gathered first so that no file is
 * renamed while the folder is being read. */
typedef struct Walk {
    Regions    *r;
    RegionsPos *out;
    int         cap, count;
    RegionsPos *found;   /* OWNED while compacting: SDL_realloc'd, freed by regions_compact_all */
    int         found_count, found_cap;
    bool        compact, ok;
    SaveWhy    *why;
} Walk;

/* Adds a region to w->found, growing it as needed. */
static bool remember(Walk *w, int rx, int rz)
{
    if (w->found_count == w->found_cap) {
        const int cap = w->found_cap == 0 ? 64 : w->found_cap * 2;
        RegionsPos *more = SDL_realloc(w->found, (size_t)cap * sizeof *more);
        if (more == NULL) return false;
        w->found = more;
        w->found_cap = cap;
    }
    w->found[w->found_count++] = (RegionsPos){ rx, rz };
    return true;
}

/* One stored chunk's position, from its region and its place in the index. */
static RegionsPos place_to_pos(const Region *g, int i)
{
    /* The region's corner plus the place: done in unsigned numbers, which
     * wrap instead of overflowing, then taken back (the sum is an int). */
    const Uint32 x = (Uint32)g->rx * REGION_SIDE + (Uint32)(i % REGION_SIDE);
    const Uint32 z = (Uint32)g->rz * REGION_SIDE + (Uint32)(i / REGION_SIDE);
    return (RegionsPos){ (int)(Sint32)x, (int)(Sint32)z };
}

static SDL_EnumerationResult SDLCALL walk_file(void *data, const char *dir, const char *name)
{
    (void)dir;
    Walk *w = data;
    int rx = 0, rz = 0;
    if (!region_name(name, &rx, &rz)) return SDL_ENUM_CONTINUE;
    if (w->compact) {
        if (remember(w, rx, rz)) return SDL_ENUM_CONTINUE;
        savefs_why(w->why, "out of memory listing the regions");
        w->ok = false;
        return SDL_ENUM_FAILURE;
    }
    Region *g = regions_get(w->r, rx, rz, false, w->why);
    if (g == NULL) {
        w->ok = false;
        return SDL_ENUM_FAILURE;
    }
    if (g->refused) return SDL_ENUM_CONTINUE;   /* counted in stats.damaged when it was refused */
    for (int i = 0; i < REGION_CHUNKS; i++) {
        if (g->work[i].first == 0) continue;
        if (w->out != NULL && w->count < w->cap) w->out[w->count] = place_to_pos(g, i);
        w->count++;
    }
    return SDL_ENUM_CONTINUE;
}

int regions_list(Regions *r, RegionsPos *out, int cap, SaveWhy *why)
{
    if (!r->made) return -1;
    Walk w = { r, out, cap, 0, NULL, 0, 0, false, true, why };
    (void)SDL_EnumerateDirectory(r->folder, walk_file, &w);
    return w.ok ? w.count : -1;
}

int regions_compact_all(Regions *r, float min_waste, SaveWhy *why)
{
    if (!r->made || !r->writable) return -1;
    Walk w = { r, NULL, 0, 0, NULL, 0, 0, true, true, why };
    (void)SDL_EnumerateDirectory(r->folder, walk_file, &w);
    int compacted = 0;
    for (int i = 0; i < w.found_count && w.ok; i++) {
        if (regions_waste(r, w.found[i].cx, w.found[i].cz) < min_waste) continue;
        w.ok = regions_compact(r, w.found[i].cx, w.found[i].cz, why);
        compacted += w.ok;
    }
    SDL_free(w.found);
    return w.ok ? compacted : -1;
}

float regions_waste(Regions *r, int rx, int rz)
{
    Region *g = r->made ? regions_get(r, rx, rz, false, NULL) : NULL;
    if (g == NULL || !g->exists || g->refused) return 0.0f;
    Uint64 used = 0;
    for (int i = 0; i < REGION_CHUNKS; i++) used += g->work[i].sectors;
    const Uint32 span = SDL_max(g->file_sectors, g->end);
    if (span <= REGION_DATA_START) return 0.0f;
    return 1.0f - (float)used / (float)(span - REGION_DATA_START);
}

/* Copies every committed blob of 'g' that checks out into 't' from the first
 * blob sector on, putting their new places in g->work (which the caller
 * then drops). Returns the file's new length in sectors, 0 on an error. */
static Uint32 copy_blobs(Regions *r, Region *g, SaveFile *t, SaveWhy *why)
{
    Uint32 next = REGION_DATA_START;
    for (int i = 0; i < REGION_CHUNKS; i++) {
        const RegionEntry e = g->committed[i];
        g->work[i] = (RegionEntry){ 0, 0, 0 };
        if (e.first == 0) continue;
        const size_t room = (size_t)e.sectors * REGION_SECTOR;
        if (room > r->scratch_cap || !savefs_read_at(&g->file, (Uint64)e.first * REGION_SECTOR, r->scratch, room, why)) return 0;
        size_t stored = 0, raw = 0;
        int method = 0;
        Uint32 version = 0;
        const RegionsPos p = place_to_pos(g, i);
        if (regions_check_blob(r->scratch, room, p.cx, p.cz, e.gen, &stored, &method, &raw, &version) != REGION_READ_OK) {
            SDL_Log("Region %d %d: chunk %d %d is damaged and left out of the compacted file", g->rx, g->rz, p.cx, p.cz);
            r->stats.damaged++;
            continue;
        }
        if (!savefs_write_at(t, (Uint64)next * REGION_SECTOR, r->scratch, room, why)) return 0;
        g->work[i] = (RegionEntry){ next, e.sectors, e.gen };
        next += e.sectors;
    }
    return next;
}

bool regions_compact(Regions *r, int rx, int rz, SaveWhy *why)
{
    if (!r->made || !r->writable) {
        savefs_why(why, "the region store is %s", r->made ? "read-only" : "not open");
        return false;
    }
    Region *g = regions_get(r, rx, rz, false, why);
    if (g == NULL) return false;
    if (!g->exists) return true;
    if (g->refused) {
        savefs_why(why, "region %d %d is refused: %s", rx, rz, g->why);
        return false;
    }
    if (!regions_commit_one(r, g, why)) return false;
    char path[SAVE_PATH_MAX], tmp[SAVE_PATH_MAX];
    if (!regions_path(r, rx, rz, "", path, sizeof path) || !regions_path(r, rx, rz, ".tmp", tmp, sizeof tmp)) {
        savefs_why(why, "the region's path is too long");
        return false;
    }
    SaveFile t;
    if (!savefs_open(&t, tmp, true, why)) return false;
    const Uint32 old_sectors = g->file_sectors;
    const Uint32 sectors = savefs_truncate(&t, 0, why) ? copy_blobs(r, g, &t, why) : 0;
    bool ok = sectors != 0;
    if (ok) {
        /* The head and both index copies (copy 1 blank), then onto the disk. */
        const size_t head = (size_t)REGION_DATA_START * REGION_SECTOR;
        SDL_memset(r->scratch, 0, head);
        regions_head_sector(r, rx, rz, r->scratch);
        regions_encode_index(g->work, g->gen + 1, 0, r->scratch + REGION_SECTOR);
        ok = savefs_write_at(&t, 0, r->scratch, head, why) && savefs_sync(&t, why);
    }
    savefs_close(&t);
    regions_drop(g);   /* the old handle; the region is read again from its file when next asked for */
    if (!ok) return false;
    char dir[SAVE_PATH_MAX];
    if (!savefs_rename(tmp, path, why) || !savefs_dir_of(path, dir, sizeof dir) || !savefs_sync_dir(dir, why)) return false;
    r->stats.bytes_on_disk = r->stats.bytes_on_disk + (Uint64)sectors * REGION_SECTOR - (Uint64)old_sectors * REGION_SECTOR;
    r->stats.compactions++;
    return true;
}
