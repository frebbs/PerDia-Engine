/* =============================================================================
 * systems/binfile.h: the binary save files' common form: a head that says
 * what the file is and who wrote it, then records, each with its length and
 * a checksum, so damage is found and named and nothing is half-loaded
 *
 * Text saves (systems/save.h, systems/slots.h) are for a few kilobytes a
 * person may read. A block world keeps megabytes: its chunks (in region
 * files, systems/regions.h) and a World's own state (systems/worldrec.h).
 * Those are binary, and every binary save file starts with the same HEAD:
 *
 *     offset  bytes  what
 *     0       8      the magic: "PERDIA", 0x1A, 0x0A (a text tool shows
 *                    "PERDIA" and stops; a file mangled as text is found)
 *     8       8      the KIND, ASCII, padded with 0s: "REGION", "WORLDREC"
 *     16      4      the FORMAT: the layout's version for this kind
 *     20      4      the GAME VERSION: the game's own number for what its
 *                    bytes mean (raised by the game when they change)
 *     24      32     the GAME: who wrote it (an id such as "my-game"), 0-padded
 *     56      4      E: how many bytes of the kind's own come next (0 to 64)
 *     60      E      the kind's own (a region: its position and sizes)
 *     60+E    4      CRC-32 of every byte of the head before it
 *
 * Every number in every binary save is LITTLE-ENDIAN (the low byte first),
 * written byte by byte (bin_put_u32 ...), whatever the machine; no struct is
 * ever written as it lies in memory, so padding and pointers never reach a
 * file and a file means the same on every machine.
 *
 * RECORDS (a whole file, systems/worldrec.h): after the head, any number of
 *
 *     4   tag, four ASCII letters ("SHAP", "VALS")
 *     1   method (core/compress.h: 0 stored, 1 LZ4), then 3 zero bytes
 *     4   stored bytes S        4   raw bytes (after unpacking)
 *     4   CRC-32 of the S bytes  4   CRC-32 of the 20 bytes before it
 *     S   the bytes
 *
 * and last a record tagged "END " of no bytes: a file cut short anywhere
 * lacks it. bin_verify reads the WHOLE file before anything is used: a head
 * or record that does not add up is DAMAGED (with the record named); only a
 * file that verifies is read (bin_next).
 *
 * REFUSED, WITH A REASON (BinStatus, bin_status_name): not one of ours, the
 * wrong kind, a newer format than this build reads, another game's, a newer
 * game version than the game that reads it, damaged, cut short. An OLDER
 * game version is read: the game is told it (BinHead.game_version) and moves
 * its old bytes on itself; that is the place for a game's migration of its
 * own older data, which the engine does not do.
 *
 * Ownership: nothing is allocated here. A BinWriter writes into the
 * caller's buffer (bin_file_bound says how big); a BinReader reads the
 * caller's bytes and its records point INTO them (borrowed, valid while
 * those bytes are).
 *
 * Example (from src/systems/worldrec.c):
 *         BinWriter w;
 *         bin_begin(&w, out, cap, &h);
 *         bin_record(&w, "COLS", cols, ncols, COMPRESS_LZ4, state);
 *         bin_record(&w, "VALS", vals, nvals, COMPRESS_LZ4, state);
 *         len = bin_end(&w);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "core/compress.h"
#include "systems/savefs.h"

enum {
    BIN_KIND_BYTES  = 8,
    BIN_GAME_BYTES  = 32,
    BIN_EXTRA_MAX   = 64,
    BIN_HEAD_FIXED  = 60,                                /* the head before its kind's own bytes */
    BIN_HEAD_MAX    = BIN_HEAD_FIXED + BIN_EXTRA_MAX + 4,
    BIN_RECORD_HEAD = 24,                                /* a record's bytes before its own */
};

/* Little-endian numbers in and out of a byte array (the caller checks room). */
static inline void bin_put_u16(Uint8 *p, Uint32 v) { p[0] = (Uint8)v; p[1] = (Uint8)(v >> 8); }
static inline void bin_put_u32(Uint8 *p, Uint32 v)
{
    p[0] = (Uint8)v; p[1] = (Uint8)(v >> 8); p[2] = (Uint8)(v >> 16); p[3] = (Uint8)(v >> 24);
}
static inline void bin_put_u64(Uint8 *p, Uint64 v)
{
    bin_put_u32(p, (Uint32)v);
    bin_put_u32(p + 4, (Uint32)(v >> 32));
}
static inline Uint32 bin_get_u16(const Uint8 *p) { return (Uint32)p[0] | (Uint32)p[1] << 8; }
static inline Uint32 bin_get_u32(const Uint8 *p)
{
    return (Uint32)p[0] | (Uint32)p[1] << 8 | (Uint32)p[2] << 16 | (Uint32)p[3] << 24;
}
static inline Uint64 bin_get_u64(const Uint8 *p) { return (Uint64)bin_get_u32(p) | (Uint64)bin_get_u32(p + 4) << 32; }
/* A signed 32-bit number through its bit pattern (defined for every value). */
static inline void bin_put_i32(Uint8 *p, Sint32 v) { bin_put_u32(p, (Uint32)v); }
static inline Sint32 bin_get_i32(const Uint8 *p)
{
    const Uint32 u = bin_get_u32(p);
    return u <= 0x7FFFFFFFu ? (Sint32)u : (Sint32)(u - 0x80000000u) - 0x7FFFFFFF - 1;
}

/* The CRC-32 zip, zlib and PNG use (the same numbers as core/png_write.h's
 * png_crc32), eight bytes a step: start with 0 and feed the bytes in any
 * number of pieces, each call handed the result of the one before.
 * bin_crc32(0, "123456789", 9) is 0xCBF43926. */
Uint32 bin_crc32(Uint32 crc, const void *bytes, size_t len);

/* What a head says (the magic and checksum are the file's business). */
typedef struct BinHead {
    char   kind[BIN_KIND_BYTES + 1];   /* "REGION", 0-terminated */
    Uint32 format;
    Uint32 game_version;
    char   game[BIN_GAME_BYTES + 1];   /* 0-terminated */
    Uint32 extra_len;                  /* 0 to BIN_EXTRA_MAX */
    Uint8  extra[BIN_EXTRA_MAX];       /* the kind's own bytes */
} BinHead;

/* What a reader accepts: this kind, a format up to 'format', this game, a
 * game version up to 'game_version'. */
typedef struct BinExpect {
    const char *kind;
    Uint32      format;
    const char *game;
    Uint32      game_version;
} BinExpect;

/* Why a file was refused (or BIN_OK). */
typedef enum BinStatus {
    BIN_OK,
    BIN_MISSING,        /* no such file */
    BIN_NOT_OURS,       /* no magic: not a binary save of this engine */
    BIN_WRONG_KIND,     /* a save of another kind (a region where a World record was asked for) */
    BIN_TOO_NEW,        /* a newer format than this build reads */
    BIN_OTHER_GAME,     /* another game wrote it */
    BIN_GAME_TOO_NEW,   /* a newer version of the game wrote it */
    BIN_DAMAGED,        /* a checksum or a length that does not add up */
    BIN_CUT_SHORT,      /* ends before its last record */
    BIN_IO,             /* the disk refused (the reason is in the SaveWhy) */
    BIN_MISMATCH,       /* whole, but its contents do not fit what reads it (systems/worldrec.h names the field) */
} BinStatus;

/* The status's name in lower case ("damaged", "another game"). */
const char *bin_status_name(BinStatus s);

/* Fills 'h' (out) for writing: 'kind', 'format', 'game', 'game_version',
 * no extra bytes. Strings are cut to fit. */
void bin_head_init(BinHead *h, const char *kind, Uint32 format, const char *game, Uint32 game_version);

/* Writes the head into 'out' (at least BIN_HEAD_MAX bytes) and returns its
 * length, BIN_HEAD_FIXED + extra_len + 4. */
size_t bin_head_write(const BinHead *h, Uint8 *out);

/* Reads a head from the 'len' bytes at 'p' into 'h', checks it against
 * 'want' and returns BIN_OK (with '*head_len' its length) or why not, with
 * a sentence in 'why' (which may be NULL). */
BinStatus bin_head_read(const Uint8 *p, size_t len, const BinExpect *want, BinHead *h, size_t *head_len, SaveWhy *why);

/* ---- Whole files of records --------------------------------------------------- */

/* The most bytes a file of 'records' records holding 'raw' bytes in all can
 * take (every record packed at its worst): size a BinWriter's buffer. */
size_t bin_file_bound(int records, size_t raw);

/* A file built in the caller's buffer. 'ok' goes false when it runs out of
 * room; bin_end then returns 0. */
typedef struct BinWriter {
    Uint8 *out;    /* BORROWED: the caller's */
    size_t cap, len;
    bool   ok;
} BinWriter;

void bin_begin(BinWriter *w, Uint8 *out, size_t cap, const BinHead *h);

/* Adds a record: 'len' bytes packed by 'method' (the bytes are stored when
 * packing does not help; 'state' is needed for LZ4). 'tag' is 4 letters. */
void bin_record(BinWriter *w, const char *tag, const void *bytes, size_t len, CompressMethod method, CompressState *state);

/* Adds the "END " record; returns the file's length, or 0 if anything did
 * not fit. */
size_t bin_end(BinWriter *w);

/* One record as read: 'stored' points into the reader's bytes. */
typedef struct BinRecord {
    char         tag[5];
    int          method;
    const Uint8 *stored;   /* BORROWED */
    size_t       stored_len, raw_len;
} BinRecord;

/* Reads a whole file's bytes, after bin_verify said BIN_OK. */
typedef struct BinReader {
    const Uint8 *bytes;    /* BORROWED */
    size_t       len, at;
    BinHead      head;
} BinReader;

/* Checks the whole file: its head against 'want', then every record's
 * checksums and lengths, up to "END " and nothing after it. BIN_OK fills
 * 'r' ready for bin_next; otherwise the reason, and the sentence in 'why'
 * names the record ("record 2 (VALS): checksum"). */
BinStatus bin_verify(BinReader *r, const Uint8 *bytes, size_t len, const BinExpect *want, SaveWhy *why);

/* The next record (true), or false at "END ". */
bool bin_next(BinReader *r, BinRecord *rec);

/* The first record tagged 'tag' (from the start), or false. */
bool bin_find(BinReader *r, const char *tag, BinRecord *rec);

/* Unpacks a record into 'dst', which must hold rec->raw_len bytes. False
 * when the packed bytes are damaged (their checksum held, so: a bug or a
 * hostile file). */
bool bin_unpack(const BinRecord *rec, void *dst);

/* ---- Whole files on the disk ------------------------------------------------- */

/* Loads 'path' (at most 'max' bytes) and verifies it; on BIN_OK '*bytes'
 * is OWNED by the caller (SDL_free it, then the reader's records are gone)
 * and 'r' is ready. When "<path>" is missing or damaged, "<path>.bak" (the
 * one before: savefs_write_whole) is tried, and '*from_backup' says it was
 * used; the reason the first was passed over is in 'why'. */
BinStatus bin_load(const char *path, size_t max, const BinExpect *want, BinReader *r, Uint8 **bytes,
                   bool *from_backup, SaveWhy *why);
