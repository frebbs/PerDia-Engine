/* =============================================================================
 * systems/regions.h: many chunks' blobs kept in a few files, by position,
 * safe against a crash in the middle of a write
 *
 * A block world is made of CHUNKS (columns of blocks), each kept as a blob
 * of bytes the grid writes and reads itself: a few bytes for empty sky, a
 * few hundred kilobytes at most, rewritten often. One file per chunk would
 * be millions of files; one file for the world would be rewritten whole.
 * So chunks are grouped in REGIONS: a square of 32 x 32 chunks per file,
 * found by position, each blob kept in whole SECTORS of 4 KB inside it.
 *
 * POSITIONS are whole numbers, any int, negative or huge: chunk (cx, cz) is
 * in region (floor(cx / 32), floor(cz / 32)) at place (cx - 32 rx, cz - 32 rz)
 * inside it (regions_region_of, regions_place_of: written out, because C's
 * '/' and '>>' do not round negative numbers down). Its file is
 * "<folder>/r.<rx>.<rz>.region".
 *
 * A REGION FILE (every number little-endian; sectors of 4096 bytes):
 *
 *     sector 0       the head (systems/binfile.h): kind "REGION", format,
 *                    the game and its version; its own bytes: rx, rz, 32,
 *                    4096 and 5 (the region's side, the sector's size and
 *                    the sectors of one index copy, all checked on reading)
 *     sectors 1-5    INDEX COPY 0 }  the two copies of the index: each
 *     sectors 6-10   INDEX COPY 1 }  "PIDX", its number, a GENERATION (how
 *                    many commits made it), 1024 entries and two CRC-32s;
 *                    an entry is { first sector, sectors, blob generation },
 *                    16 bytes, place z * 32 + x; first sector 0: no blob
 *     sector 11 on   the BLOBS, each in whole sectors:
 *                      "PBLB", cx, cz, generation, stored bytes, raw bytes,
 *                      method, 3 zeros, the game's version, CRC-32 of the
 *                      stored bytes, CRC-32 of the 40 bytes before it
 *                      (44 bytes), then the stored bytes (LZ4 or as they
 *                      are: core/compress.h), then zeros to the sector's end
 *
 * HOW A CRASH CAN NEVER COST THE INDEX OR ANOTHER CHUNK (decided 2026-12-19:
 * copy-on-write of the blobs and two index copies, in place of rewriting a
 * blob in place, which a torn write would leave as neither the old blob nor
 * the new). The file on the disk always has one COMMITTED index: the valid
 * copy with the higher generation.
 *   1. A blob is written only into sectors that the committed index does
 *      not name (free sectors, first fit; the file grows when none fit), so
 *      no committed blob is ever touched.
 *   2. A commit (regions_commit) forces those blobs onto the disk (sync),
 *      then writes the whole index into the OTHER copy with the generation
 *      one higher, and syncs again. Until that second sync ends, the older
 *      copy is the committed one, and everything it names is untouched (1).
 *      A torn index write fails its CRC and the older copy stands.
 *   3. Only after the commit are the sectors of the replaced and deleted
 *      blobs free again: from then on the newer copy names nothing in them.
 * So a crash anywhere loses at most the writes made since the last commit
 * (each such chunk reads as it was at that commit), never the index, never
 * a chunk committed before. A blob's own head names its position and
 * generation, so one that does not belong where the index points is found
 * (REGION_READ_STALE, after a damaged newest copy sent a reader back to the
 * older one), and its CRC finds damage (REGION_READ_DAMAGED); the other
 * chunks read on. Old space is reused; regions_compact rewrites a
 * fragmented region tightly into a new file and renames it over the old
 * (a crash in it leaves the old file as it was).
 *
 * LIMITS: a blob up to REGION_BLOB_MAX (1 MB) before packing; a region file
 * up to REGION_SECTORS_MAX sectors (1 GB); REGIONS_OPEN_MAX region files
 * open at once (the least recently used is committed and closed to open
 * another).
 *
 * VERSIONS: the head's format and game are checked when a region opens; a
 * region refused (another game's, a newer format, a damaged head, two
 * damaged index copies) answers every read with its reason and is never
 * written. Each blob carries the game's version when it was written
 * (RegionRead.version): a blob from a NEWER game version is refused
 * (REGION_READ_TOO_NEW); an older one is read, and moving its bytes on is
 * the game's own business (the grid's migration hook, not built here).
 *
 * THREADS: one thread at a time (systems/chunkstore.h runs it on an I/O
 * thread of its own so a frame never waits for the disk). Ownership: the
 * Regions is the caller's; regions_open allocates its pool (the open
 * regions, about 64 KB each, and one scratch buffer of about 1 MB) and
 * regions_close frees it. No write, read, delete or commit allocates after
 * that (regions_compact_all allocates the list of region files it walks,
 * for the length of the call). Blobs handed in are borrowed for the call; a
 * read writes into the caller's buffer.
 *
 * Example (from tests/test_regions.c):
 *     REQUIRE(regions_open(&g_r, folder, GAME, 3, true, &why));
 *     ...
 *     const bool ok = regions_write(r, cx, cz, g_want, len, &why);
 *     ...
 *     REQUIRE(regions_commit(&g_r, &why));
 *     ...
 *     const RegionRead got = regions_read(r, cx, cz, g_got, sizeof g_got, &why);
 *     return got.status == REGION_READ_OK && got.len == len && same_bytes(g_got, g_want, len);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "core/compress.h"
#include "systems/savefs.h"

enum {
    REGION_FORMAT      = 1,             /* the layout above; raised when it changes */
    REGION_SIDE        = 32,            /* chunks along a region's side */
    REGION_CHUNKS      = REGION_SIDE * REGION_SIDE,
    REGION_SECTOR      = 4096,          /* bytes; a file system's block, so a sector's write touches no other chunk's */
    REGION_INDEX_SECTORS = 5,           /* one index copy: 32 bytes and 1024 x 16, rounded up */
    REGION_DATA_START  = 1 + 2 * REGION_INDEX_SECTORS,   /* the first blob sector */
    REGION_SECTORS_MAX = 1 << 18,       /* a file's sectors at most: 1 GB */
    REGION_BLOB_MAX    = 1 << 20,       /* a blob's bytes at most, before packing */
    REGION_BLOB_HEAD   = 44,
    REGIONS_OPEN_MAX   = 16,            /* region files open at once */
    REGION_GAME_MAX    = 32,
};

/* The region a chunk coordinate is in: floor(c / 32), for every int. */
static inline int regions_region_of(int c)
{
    return c >= 0 ? c / REGION_SIDE : -((-(c + 1)) / REGION_SIDE) - 1;   /* -(c + 1) cannot overflow */
}

/* The chunk's place along that side of its region, 0 to 31. */
static inline int regions_place_of(int c)
{
    return c - regions_region_of(c) * REGION_SIDE;
}

/* A chunk's position. */
typedef struct RegionsPos {
    int cx, cz;
} RegionsPos;

/* What a read found. */
typedef enum RegionReadStatus {
    REGION_READ_OK,
    REGION_READ_MISSING,     /* nothing stored there (never written, or deleted) */
    REGION_READ_DAMAGED,     /* its bytes fail their checksum, or are cut short */
    REGION_READ_STALE,       /* the index points at another chunk's (or another generation's) blob */
    REGION_READ_TOO_NEW,     /* written by a newer version of the game */
    REGION_READ_TOO_SMALL,   /* the buffer lent is smaller than the blob ('len' says how big) */
    REGION_READ_REFUSED,     /* the whole region file is refused (its reason in 'why') */
    REGION_READ_IO,          /* the disk refused */
} RegionReadStatus;

/* The status's name in lower case ("stale"). */
const char *regions_read_status_name(RegionReadStatus s);

/* The answer of regions_read. */
typedef struct RegionRead {
    RegionReadStatus status;
    size_t           len;       /* the blob's bytes (also for TOO_SMALL) */
    Uint32           version;   /* the game's version that wrote it */
    int              method;    /* how it was packed on the disk (core/compress.h) */
} RegionRead;

/* Counts since regions_open. */
typedef struct RegionsStats {
    Uint64 bytes_on_disk;    /* the region files' sizes, all of them in the folder */
    Uint64 raw_written;      /* blob bytes handed to regions_write */
    Uint64 stored_written;   /* the same after packing (raw / stored: the ratio) */
    Uint64 written, read, deleted, commits, compactions;
    Uint64 damaged;          /* reads that found damage or a stale entry, and regions refused */
} RegionsStats;

/* One open region file. The fields are the module's own (systems/regions.c). */
typedef struct RegionEntry {
    Uint32 first, sectors;   /* first 0: empty */
    Uint64 gen;
} RegionEntry;

typedef struct Region {
    bool        used;                     /* this pool slot holds a region */
    bool        exists;                   /* its file exists (false: none yet, nothing stored) */
    bool        refused;                  /* its file is refused: 'why' says why */
    bool        dirty;                    /* 'work' differs from 'committed' */
    int         rx, rz;
    int         copy;                     /* the index copy that holds 'gen' */
    Uint64      gen;                      /* the committed index's generation */
    Uint64      last_use;                 /* for closing the least recently used */
    Uint32      end;                      /* one past the highest sector in use */
    Uint32      file_sectors;             /* the file's length in sectors */
    SaveFile    file;
    char        why[SAVE_WHY_MAX];
    RegionEntry committed[REGION_CHUNKS]; /* what the disk's index says */
    RegionEntry work[REGION_CHUNKS];      /* with the writes since the last commit */
    Uint64      in_use[REGION_SECTORS_MAX / 64];   /* a bit a sector: named by 'committed' or 'work' */
} Region;

/* The store of one world's region files. */
typedef struct Regions {
    bool           made;
    bool           writable;
    char           folder[SAVE_PATH_MAX];
    char           game[REGION_GAME_MAX + 1];
    Uint32         game_version;
    Uint64         clock;
    Region        *pool;      /* OWNED: REGIONS_OPEN_MAX regions */
    Uint8         *scratch;   /* OWNED: one blob packed, or a region's head and index */
    size_t         scratch_cap;
    CompressState *state;     /* OWNED: LZ4's table */
    RegionsStats   stats;
} Regions;

/* Opens the store of region files in 'folder' (made if 'writable' and
 * missing) for the game 'game' at version 'game_version'. Nothing is read
 * yet but the folder's list (for bytes_on_disk); a region file is opened
 * when a chunk of it is first asked for. With 'writable' false nothing is
 * ever written (a run that must not change the player's files). */
bool regions_open(Regions *r, const char *folder, const char *game, Uint32 game_version, bool writable, SaveWhy *why);

/* Commits every region with writes since its last commit, closes the files
 * and frees the pool. A commit that fails is logged (and the writes since
 * the last good commit are lost: the files stay as that commit left them). */
void regions_close(Regions *r);

/* Closes everything WITHOUT committing, as if the program had stopped
 * there: what is on the disk is what was on it. For the crash tests. */
void regions_abandon(Regions *r);

/* Stores 'len' bytes (0 to REGION_BLOB_MAX) as chunk (cx, cz)'s blob,
 * packed with LZ4 (stored when that does not help), in free sectors. A
 * read sees it at once; the disk's index names it at the next commit. */
bool regions_write(Regions *r, int cx, int cz, const void *blob, size_t len, SaveWhy *why);

/* Removes chunk (cx, cz)'s blob (none stored: fine). Its sectors are free
 * after the next commit. */
bool regions_delete(Regions *r, int cx, int cz, SaveWhy *why);

/* Reads chunk (cx, cz)'s blob into 'dst' ('cap' bytes). */
RegionRead regions_read(Regions *r, int cx, int cz, void *dst, size_t cap, SaveWhy *why);

/* Commits every region written since its last commit (HOW A CRASH ...). A
 * region whose commit fails is closed and opened again from the disk next
 * time it is asked for: its writes since the commit before are lost. */
bool regions_commit(Regions *r, SaveWhy *why);

/* The positions of every stored chunk in the folder, region file by region
 * file, into 'out' (at most 'cap'; NULL with 0 to count). Returns how many
 * there are in all (may be more than 'cap'), or -1 on an error. Opens every
 * region file: a call for a quiet moment. */
int regions_list(Regions *r, RegionsPos *out, int cap, SaveWhy *why);

/* Rewrites region (rx, rz) tightly into a new file and puts it in the old
 * one's place: free space between blobs is given back, the file shortens.
 * A blob found damaged on the way is left out (counted in stats.damaged).
 * For a quiet moment. */
bool regions_compact(Regions *r, int rx, int rz, SaveWhy *why);

/* The share of region (rx, rz)'s blob sectors that hold nothing (0 to 1):
 * how much regions_compact would give back. 0 for a region with no file. */
float regions_waste(Regions *r, int rx, int rz);

/* Compacts every region in the folder whose waste is at least 'min_waste'
 * (0.25, say); returns how many were compacted, or -1 on an error. */
int regions_compact_all(Regions *r, float min_waste, SaveWhy *why);

/* The counts since regions_open. */
RegionsStats regions_stats(const Regions *r);
