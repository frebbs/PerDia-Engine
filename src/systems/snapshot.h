/* =============================================================================
 * systems/snapshot.h: a running world kept as bytes (a checkpoint, a mid-level save)
 *
 * A SNAPSHOT is the state of a running world, kept as a block of bytes that
 * can be put back later. One mechanism serves two uses:
 *
 *   a CHECKPOINT  the bytes are kept in memory (a buffer in the World or a
 *                 static) and restored when the player dies;
 *   a SAVE        the same bytes are written to a file and restored by
 *                 "Continue" or a quick-load, in the middle of a level.
 *
 * (systems/slots.h keeps a story's PROGRESS as named values in text; this
 * keeps the WORLD itself, as it is, in binary. A game may use both.)
 *
 * HOW A GAME USES IT. The game REGISTERS the blocks of plain data that make
 * up its world, by name: pointer-free arrays and structs ("player",
 * "enemies", "pickups", "doors"). It builds a SnapSet on the stack for each
 * call, because the set holds pointers INTO the World (borrowed: the set
 * never owns or frees them) and so must never be stored. The engine then
 * encodes the blocks into a byte buffer, or decodes bytes back into the
 * blocks. The engine knows nothing of any game.
 *
 *   PURE (no file, no clock, no malloc: a World may call these):
 *     snap_set_begin / snap_set_add   build the set
 *     snap_set_add_live               a block of which only a front part is live
 *     snap_set_bound                  the most bytes snap_encode can write
 *     snap_encode                     the blocks to bytes
 *     snap_decode                     bytes back into the blocks, or refused
 *     snap_key, snap_key_add          a stable 64-bit hash, for a key
 *
 *   FILES (the edge between the rules and the disk: called from a game's
 *   hooks between frames, never from the World):
 *     snap_save_file, snap_load_file, snap_delete_file
 *
 * THE BYTES (little-endian numbers; the data of a block as this machine
 * holds it):
 *     header   magic "PDSN", format, game version, key (8 bytes), block
 *              count, total length, and a CRC-32 of those bytes
 *     blocks   each: name length (1), name, raw size (4), live size (4),
 *              encoded length (4), the encoded data, and the CRC-32 of the
 *              live bytes
 * The data is ZERO-RUN encoded: a byte that is not 0 is written as it is, a
 * run of zero bytes as a 0 followed by the run's length (a count of 7 bits
 * per byte, so a run of 200,000 zeros costs 4 bytes). A pool that is mostly
 * empty therefore costs little. The worst case (a zero between every other
 * byte) is one and a half times the raw size; snap_set_bound says exactly.
 *
 * LIVE SIZE. A pool filled from the front (a count of slots in use, the
 * first 'count' of them) holds its state in its first bytes; the rest is
 * never read. snap_set_add_live gives such a block its LIVE size, the bytes
 * that matter now: only those are encoded, the bound counts only those, and
 * decoding writes them and sets the rest of the block to zero. So a buffer
 * sized by the bound follows what the world holds, not the most it could
 * hold. (Decided 2026-12-18: a block reports its live size, rather than the
 * snapshot being streamed to a file in chunks. A checkpoint is kept in
 * memory and put back without a file, and the all-or-nothing decode reads
 * the whole stream twice: both need the bytes in one buffer, and a live
 * size is what shrinks that buffer.) The live size is the ENCODER's: a
 * decode takes whatever live size the stream holds (at most the block's
 * size), so a pool that held 40 slots when saved decodes into the same pool
 * holding 3 now.
 *
 * ON PURPOSE: ints and floats are written as the raw bytes of THIS machine
 * and build. A save is for the build's layout: when a struct changes size,
 * the sizes in the set no longer match the bytes and snap_decode says
 * SNAP_MISMATCH (it never reads past a block or crashes). A change that
 * keeps a size but changes what the bytes mean (a field swapped for
 * another) is the game's to mark: raise 'version' (below) or fold it in the
 * key. Byte order differs between machines that share no file, so a save is
 * not carried from one kind of machine to another.
 *
 * VERSION AND KEY. 'version' is the game's number for what its blocks mean:
 * an older snapshot (version <= the set's) decodes, a newer one is
 * SNAP_TOO_NEW. 'key' is what the bytes are valid FOR: hash the level's name
 * and its text (snap_key, snap_key_add) and a snapshot of another level, or
 * of the same level after its file was edited, is SNAP_MISMATCH and the
 * level starts from its beginning instead.
 *
 * ALL OR NOTHING. snap_decode first walks and verifies the whole stream (the
 * header, the format, the version, the key, the same blocks in the same
 * order with the same sizes, every CRC, the exact length) and only then
 * writes into the blocks. On any status but SNAP_OK not one byte of a block
 * has changed, so a damaged file or a hostile one costs the game nothing.
 * It never reads outside 'bytes' or writes outside a block. Blocks must not
 * overlap one another.
 *
 * OWNERSHIP. A SnapSet is plain data (about 1.3 KB) holding BORROWED
 * pointers; the bytes are the caller's buffer ('out' and 'bytes' are never
 * kept). Size a buffer with snap_set_bound (it can sit in the World as a
 * static array of the largest bound), so nothing is allocated.
 *
 * Example (from labs/game/lab_snapshot.c):
 *     SnapSet set;
 *     snap_set_begin(&set, LAB_GAME_VERSION, snap_key("dots", 4));
 *     snap_set_add(&set, "dots", s->dots, sizeof s->dots);   // an array
 *     snap_set_add(&set, "count", &s->counter, sizeof s->counter);
 *     const size_t used = snap_encode(&set, s->checkpoint, sizeof s->checkpoint);   // a checkpoint
 *     ...
 *     const SnapStatus st = snap_decode(&set, s->checkpoint, used);   // on a death
 * and in a game's hook, a file as well:
 *     snap_save_file(path, buffer, used);
 *     const size_t got = snap_load_file(path, buffer, sizeof buffer);
 *     if (got > 0 && snap_decode(&set, buffer, got) == SNAP_OK) { ... }
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include <SDL3/SDL_stdinc.h>   /* Uint64 */

enum {
    SNAP_BLOCKS_MAX = 32,   /* blocks one set holds */
    SNAP_NAME_LEN   = 24,   /* a block's name, '\0' included */
    SNAP_FORMAT     = 2,    /* this module's byte format; raised only if the layout of the bytes changes (2: a block's live size) */
};

/* What decoding found. */
typedef enum SnapStatus {
    SNAP_OK,         /* the blocks now hold the snapshot */
    SNAP_DAMAGED,    /* cut short, extended, a bad checksum, garbage */
    SNAP_TOO_NEW,    /* written by a newer format or a newer game version */
    SNAP_MISMATCH,   /* another key (another level), another layout of blocks (names, order, sizes, count) or an older format */
} SnapStatus;

/* One block: a name, and the game's own memory it stands for. */
typedef struct SnapBlock {
    char   name[SNAP_NAME_LEN];   /* letters, digits, '_', '.', '-'; unique in its set */
    void  *data;                  /* BORROWED: the game's memory (an array or a struct with no pointer in it) */
    size_t size;                  /* its size in bytes, from sizeof */
    size_t live;                  /* the front part encoded (1 .. size; size for snap_set_add) */
} SnapBlock;

/* The blocks of one world, in order, and what they are valid for. Plain
 * data holding pointers into the World: build it on the stack for each call,
 * never store it. */
typedef struct SnapSet {
    SnapBlock blocks[SNAP_BLOCKS_MAX];
    int       count;     /* blocks[0 .. count-1] are in use */
    int       version;   /* the game's number for what its blocks mean (>= 0) */
    Uint64    key;       /* what the bytes are valid for */
} SnapSet;

/* ---- The pure half ------------------------------------------------------- */

/* Empties '*s' and sets its game version and key. 'version' is the newest
 * snapshot version this build reads; 'key' is what the bytes must be valid
 * for (snap_key of the level's name, say). */
void snap_set_begin(SnapSet *s, int game_version, Uint64 key);

/* Adds a block called 'name' standing for 'size' bytes at 'data' (borrowed).
 * False, and the set unchanged, if the set is full, the name is empty, too
 * long (SNAP_NAME_LEN-1 characters at most), already used or has a character
 * outside letters, digits, '_', '.' and '-', or 'data' is NULL or 'size' is
 * 0 or more than 1 GiB. */
bool snap_set_add(SnapSet *s, const char *name, void *data, size_t size);

/* As snap_set_add, for a block whose state is only its first 'live' bytes
 * (a pool of 'count' slots in use at the front: live = count * sizeof
 * slot). Only those are encoded and counted by snap_set_bound; snap_decode
 * writes them and sets bytes live .. size-1 of the block to zero. 'live'
 * may be 0 (nothing in use: only zeros come back) and is at most 'size'
 * (false, and the set unchanged, if more; and as snap_set_add otherwise).
 * 'size' is still the block's whole size: it is what a decode checks the
 * layout by. Example (from labs/game/lab_snapshot.c; dots_live is the bytes
 * up to the last dot in use, as a dot takes the first free place):
 *     snap_set_add_live(set, "dots", s->world.dots, sizeof s->world.dots, dots_live(s)); */
bool snap_set_add_live(SnapSet *s, const char *name, void *data, size_t size, size_t live);

/* An upper bound on what snap_encode writes for this set as it is now (its
 * blocks' live sizes): a buffer of this size always suffices. 0 for an
 * empty set. */
size_t snap_set_bound(const SnapSet *s);

/* Encodes the set into 'out' ('cap' bytes). Returns the bytes written, or 0
 * if 'cap' is too small or the set is empty ('out' may hold anything then).
 * A buffer of snap_set_bound(s) bytes never fails. */
size_t snap_encode(const SnapSet *s, void *out, size_t cap);

/* Decodes 'len' bytes into the set's blocks, ALL OR NOTHING: see the header.
 * SNAP_OK: every block holds what was encoded (its live bytes, then zeros
 * to its end). Any other status: no block byte has changed. An empty set,
 * and bytes of an older format, are SNAP_MISMATCH. */
SnapStatus snap_decode(const SnapSet *s, const void *bytes, size_t len);

/* A stable 64-bit hash (FNV-1a) of 'len' bytes, the same on every machine:
 * for a key. snap_key_add continues a hash ('key' from an earlier call), so
 * several pieces chain: snap_key_add(snap_key(name, n), text, m). */
Uint64 snap_key(const void *data, size_t len);
Uint64 snap_key_add(Uint64 key, const void *data, size_t len);

/* ---- The file half ------------------------------------------------------- */

/* Writes 'len' bytes to 'path' atomically (a ".tmp" file renamed over the
 * old one, as kv_write_file does). A NULL or "" path is an unattended run:
 * false, quietly, and nothing is touched. */
bool snap_save_file(const char *path, const void *bytes, size_t len);

/* Reads the file at 'path' whole into 'buf' ('cap' bytes). Returns the bytes
 * read, or 0 if there is no file, it is empty, it is larger than 'cap' (it
 * would be cut: never half-read) or the path is NULL or "". */
size_t snap_load_file(const char *path, void *buf, size_t cap);

/* Removes the file. True if there is no file now (one that was never there
 * is fine); false for a NULL or "" path or a file that could not be removed. */
bool snap_delete_file(const char *path);
