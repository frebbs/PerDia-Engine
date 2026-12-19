/* =============================================================================
 * systems/regions_internal.h: what the region store's three files share
 * (not for callers: systems/regions.h is the interface)
 *
 *   regions.c          opening the store, writing, reading, deleting, committing
 *   regions_file.c     a region file's head and index, the pool of open
 *                      regions, the bitmap of sectors in use
 *   regions_compact.c  listing what is stored, compaction
 * ============================================================================= */
#pragma once

#include "systems/regions.h"

/* The region (rx, rz) in the pool, opened (or made, with 'create') if it
 * is not there yet; the least recently used region is committed and closed
 * to make room. Never NULL but on an error (in 'why'). The region may have
 * no file yet (exists false: only when not 'create') or be refused. */
Region *regions_get(Regions *r, int rx, int rz, bool create, SaveWhy *why);

/* Commits one region (regions.h, "HOW A CRASH ..."). On a failure the
 * region is dropped from the pool and false returned. */
bool regions_commit_one(Regions *r, Region *g, SaveWhy *why);

/* Closes a region's file and frees its pool slot, committing nothing. */
void regions_drop(Region *g);

/* The path of region (rx, rz)'s file in the store's folder, with 'suffix'
 * ("" or ".tmp") after it. False if it did not fit. */
bool regions_path(const Regions *r, int rx, int rz, const char *suffix, char *out, size_t size);

/* Writes region (rx, rz)'s head into 'out' (one sector, zero-padded). */
void regions_head_sector(const Regions *r, int rx, int rz, Uint8 *out);

/* Writes the index copy 'copy' (0 or 1) of 'entries' at generation 'gen'
 * into 'out' (REGION_INDEX_SECTORS sectors, zero-padded). */
void regions_encode_index(const RegionEntry *entries, Uint64 gen, int copy, Uint8 *out);

/* Takes the sectors at 'first' .. first + n - 1 (in use) or gives them back. */
void regions_mark(Region *g, Uint32 first, Uint32 n, bool in_use);

/* Finds 'n' free sectors in a row (the first that fit, after the index):
 * true with '*first'. False when the file would pass REGION_SECTORS_MAX. */
bool regions_alloc(const Region *g, Uint32 n, Uint32 *first);

/* Recomputes g->end from the entries in 'work' and 'committed'. */
void regions_recount_end(Region *g);

/* Checks the blob head at 'p' (REGION_BLOB_HEAD bytes, 'room' bytes read
 * in all) against what the index entry expects. REGION_READ_OK with the
 * stored length, method, raw length and version, or DAMAGED or STALE. */
RegionReadStatus regions_check_blob(const Uint8 *p, size_t room, int cx, int cz, Uint64 gen, size_t *stored,
                                    int *method, size_t *raw, Uint32 *version);

/* A chunk's place in its region's index: z * 32 + x. */
static inline int regions_slot_of(int cx, int cz)
{
    return regions_place_of(cz) * REGION_SIDE + regions_place_of(cx);
}
