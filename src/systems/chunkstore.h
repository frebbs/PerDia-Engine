/* =============================================================================
 * systems/chunkstore.h: a world's chunks saved and loaded off the frame, on
 * a disk thread of their own, with a queue the frame never waits on
 *
 * The region files (systems/regions.h) are written with calls that wait for
 * the disk: a sync can take milliseconds, a compaction seconds. A game that
 * saves chunks as the player walks must never wait for that in a frame. A
 * ChunkStore puts a QUEUE between the game and the region files: the game
 * hands a chunk's blob to chunkstore_put and goes on at once; one THREAD of
 * the store's own takes the queue in order and does the disk's work; a read
 * is asked for (chunkstore_ask) and its answer collected later
 * (chunkstore_answer), a frame or a few after.
 *
 *     game thread                      the store's disk thread
 *     chunkstore_put(blob)  --copy-->  [queue: ops + their bytes]  -->  regions_write
 *     chunkstore_ask(dst)   ------->   [queue]                     -->  regions_read into dst
 *     chunkstore_answer()   <-------   answered, in order
 *     chunkstore_flush()    waits until the queue is empty and committed
 *
 * THE QUEUE AND ITS BOUNDS: at most CHUNKSTORE_OPS operations wait at once,
 * and their blobs take at most CHUNKSTORE_BYTES (a put COPIES the blob into
 * the store's own ring of bytes, so the caller's buffer is free the moment
 * the call returns). When either is full, a put says CHUNKSTORE_BUSY and
 * changes nothing: the caller keeps the chunk and tries again next frame.
 * Nothing in a put or an ask waits for the disk thread except a mutex held
 * for a few instructions.
 *
 * NEWER REPLACES OLDER: a put for a chunk whose earlier put (or remove) is
 * still waiting, not yet taken by the thread, marks the earlier one
 * superseded: the thread skips it. So a chunk edited every frame costs one
 * write when the disk catches up, not one a frame.
 *
 * READS SEE PENDING WRITES: chunkstore_ask first looks in the queue for the
 * newest put or remove of that chunk not yet finished; if there is one the
 * answer comes from it at once (a copy of its bytes, or "missing" for a
 * remove), so a chunk unloaded and loaded back before its write reached the
 * disk comes back as it was left. Otherwise the read is queued; it reads
 * what the puts before it left. Answers come out in the order they were
 * asked (those answered at once first, then the queue's). At most
 * CHUNKSTORE_ANSWERS reads may be asked and not yet collected.
 *
 * COMMITS (regions.h, "HOW A CRASH ..."): the thread commits when the queue
 * runs empty and after every CHUNKSTORE_COMMIT_EVERY writes under a steady
 * load; chunkstore_flush commits and waits. So a crash (or the power going)
 * loses at most what was put since the last commit: the queue, and up to
 * CHUNKSTORE_COMMIT_EVERY writes made since; each chunk so lost reads as it
 * was at that commit. Never the index, never a chunk committed before.
 * Tuned, not derived: 64 writes is about a second of a player walking
 * through new land, and a commit (two syncs and a 20 KB index write) costs a
 * few milliseconds, so a heavy stream spends most of its time writing
 * blobs. Commit after every write and the loss is one chunk, at the cost
 * measured in the notes of the branch (about a hundred chunks a second).
 *
 * THE THREADS, EXACTLY:
 *   - The GAME'S thread (one: the owner) calls every chunkstore_ function.
 *     It owns the ring of bytes (it allocates in it and frees in it), the
 *     answers waiting to be collected and the copy of the counts.
 *   - The DISK thread owns the Regions (systems/regions.h): no other thread
 *     touches a region file or its tables while the store is open.
 *   - They share the queue of operations, under one mutex: the owner fills
 *     an operation and then, under the mutex, moves 'head' past it; the
 *     thread, under the mutex, takes the operation at 'taken' (copying it,
 *     superseded flag and all); when it is done it moves 'done' past it,
 *     under the mutex, and wakes the owner if it waits. Taking the mutex
 *     makes every write before the release seen after the next take (that
 *     is what a mutex promises), so the blob's bytes the owner copied are
 *     seen by the thread, and the bytes the thread read into a caller's
 *     buffer are seen by the owner once it sees 'done' moved.
 *   - The owner frees an operation's bytes (and turns a finished read into
 *     an answer) only after 'done' has passed it, in order, so the thread
 *     never reads bytes that are being reused. A read's destination buffer
 *     is the CALLER'S, borrowed from chunkstore_ask until its answer is
 *     collected: the caller must not touch or free it before then.
 *   - The owner marks an operation superseded only while the thread has not
 *     taken it ('taken' read under the mutex), so either the thread sees the
 *     mark or the write is done; both are correct.
 *
 * OWNERSHIP: the ChunkStore is the caller's and must not move while open
 * (its thread holds its address). chunkstore_open allocates the ring of
 * bytes (CHUNKSTORE_BYTES) and the Regions' pool (regions.h); chunkstore_
 * close frees them. No call allocates after that.
 *
 * Example (from labs/game/lab_chunk_store.c):
 *         const ChunkStoreResult r = chunkstore_put(&g_store, cx_of(k), cz_of(k), g_blob, len);
 *         ...
 *         if (r != CHUNKSTORE_QUEUED) break;   // BUSY: the rest next tick
 *     ...
 *         const ChunkStoreResult r = chunkstore_ask(&g_store, cx_of(k), cz_of(k), g_reads[slot], READ_BYTES, tag);
 *     ...
 *     while (chunkstore_answer(&g_store, &a)) {
 *     ...
 *     chunkstore_close(&g_store);   // when the lab is left: flushes, the one wait for the disk
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_thread.h>
#include "systems/regions.h"

enum {
    CHUNKSTORE_OPS          = 1024,           /* operations waiting at once */
    CHUNKSTORE_BYTES        = 32 << 20,       /* bytes of blobs (and files) waiting at once: 32 MB */
    CHUNKSTORE_ANSWERS      = 256,            /* reads asked and not yet collected */
    CHUNKSTORE_COMMIT_EVERY = 64,             /* writes between commits under a steady load */
    CHUNKSTORE_NAME_MAX     = 64,             /* a whole file's name (chunkstore_put_file) */
};

/* What a put, a remove or an ask did. */
typedef enum ChunkStoreResult {
    CHUNKSTORE_QUEUED,     /* taken: the thread will do it */
    CHUNKSTORE_ANSWERED,   /* an ask answered at once from a pending put or remove */
    CHUNKSTORE_BUSY,       /* the queue (or the bytes, or the answers) is full: try again later */
    CHUNKSTORE_REFUSED,    /* never: a blob too big, a store read-only or not open */
} ChunkStoreResult;

/* A read's answer (chunkstore_answer). */
typedef struct ChunkAnswer {
    int              cx, cz;
    Uint64           tag;       /* the caller's own number, from chunkstore_ask */
    void            *dst;       /* the buffer the caller lent (its own again now) */
    RegionReadStatus status;    /* REGION_READ_OK: 'len' bytes are in 'dst' */
    size_t           len;
    Uint32           version;   /* the game's version that wrote it */
} ChunkAnswer;

/* What the store has done and holds, for a readout. */
typedef struct ChunkStoreStats {
    RegionsStats regions;       /* the disk thread's counts (systems/regions.h), as of its last operation */
    int          ops_waiting;   /* operations in the queue, taken or not */
    size_t       bytes_waiting; /* their bytes in the ring */
    int          answers_waiting;
    Uint64       superseded;    /* puts and removes skipped for a newer one */
    Uint64       busy;          /* puts, removes and asks refused for a full queue */
    Uint64       answered_from_queue;
    Uint64       errors;        /* operations the disk refused (see chunkstore_flush's why) */
} ChunkStoreStats;

/* One queued operation. The fields are the store's own (chunkstore.c). */
typedef struct ChunkOp {
    int    kind;              /* a ChunkOpKind (chunkstore.c) */
    int    cx, cz;
    bool   superseded;        /* set by the owner while the op is not taken */
    size_t data_at, data_len; /* its bytes in the ring */
    Uint64 data_end;          /* the ring's head after them: where its tail moves when freed */
    void  *dst;               /* a read's destination (the caller's) */
    size_t cap;
    Uint64 tag;
    float  min_waste;         /* a compaction's threshold */
    char   name[CHUNKSTORE_NAME_MAX];   /* a whole file's name */
    RegionRead result;        /* a read's result, written by the thread */
} ChunkOp;

/* The store. Its fields are its own: use the calls. */
typedef struct ChunkStore {
    bool            made, writable;
    char            folder[SAVE_PATH_MAX];
    Regions         regions;           /* the disk thread's alone while open */
    SDL_Thread     *thread;            /* OWNED */
    SDL_Mutex      *lock;              /* OWNED */
    SDL_Condition  *wake;              /* OWNED: the thread waits on it for work */
    SDL_Condition  *progress;          /* OWNED: the owner waits on it in a flush */
    /* Under 'lock': */
    Uint32          head, taken, done; /* operation numbers (they wrap round: compared by difference) */
    bool            stop;
    bool            held;              /* chunkstore_hold */
    ChunkStoreStats shared;            /* the thread's counts */
    char            error[SAVE_WHY_MAX];   /* the last error, "" for none since the last flush */
    /* The owner's alone: */
    Uint32          retired;           /* operations whose bytes are freed */
    Uint8          *ring;              /* OWNED: CHUNKSTORE_BYTES */
    Uint64          ring_head, ring_tail;
    ChunkAnswer     answers[CHUNKSTORE_ANSWERS];
    int             answer_first, answer_count, reads_out;
    Uint64          superseded, busy, from_queue;
    ChunkOp         ops[CHUNKSTORE_OPS];
} ChunkStore;

/* Opens the store of 'folder' (regions_open: the folder, the game and its
 * version, 'writable') and starts its thread. False, with the reason, if
 * the folder, the memory or the thread could not be had. */
bool chunkstore_open(ChunkStore *s, const char *folder, const char *game, Uint32 game_version, bool writable, SaveWhy *why);

/* Flushes (waits for the queue and a commit), stops the thread, closes the
 * region files and frees the store's memory. Answers not collected are
 * dropped (their buffers are the caller's again). Safe on a closed store. */
void chunkstore_close(ChunkStore *s);

/* Queues 'len' bytes (copied now) as chunk (cx, cz)'s blob. */
ChunkStoreResult chunkstore_put(ChunkStore *s, int cx, int cz, const void *blob, size_t len);

/* Queues the removal of chunk (cx, cz)'s blob. */
ChunkStoreResult chunkstore_remove(ChunkStore *s, int cx, int cz);

/* Asks for chunk (cx, cz)'s blob, to be read into 'dst' ('cap' bytes,
 * BORROWED until the answer is collected); 'tag' comes back in the answer. */
ChunkStoreResult chunkstore_ask(ChunkStore *s, int cx, int cz, void *dst, size_t cap, Uint64 tag);

/* The next answer, in the order asked: true and '*out' filled, or false when
 * none is ready. Call it every frame (it also frees finished operations). */
bool chunkstore_answer(ChunkStore *s, ChunkAnswer *out);

/* Queues a whole file 'name' (a plain name: no '/') in the store's folder,
 * written safely with a backup of the one before (savefs_write_whole): a
 * World's own record (systems/worldrec.h). 'len' bytes are copied now. */
ChunkStoreResult chunkstore_put_file(ChunkStore *s, const char *name, const void *bytes, size_t len);

/* Queues a compaction of every region wasting at least 'min_waste' of its
 * file (regions_compact_all): for a quiet moment. */
ChunkStoreResult chunkstore_compact(ChunkStore *s, float min_waste);

/* WAITS until everything queued before it is done and committed (on quit,
 * at a save point). False when an operation failed since the last flush,
 * with the last error's sentence in 'why'. */
bool chunkstore_flush(ChunkStore *s, SaveWhy *why);

/* WAITS for the queue, then lists every stored chunk (regions_list). */
int chunkstore_list(ChunkStore *s, RegionsPos *out, int cap, SaveWhy *why);

/* Holds the disk thread before its next operation ('held' true) or lets it
 * go on. For the tests (a queue that stays full, a put that is surely not
 * taken yet) and for a lab that shows the queue filling. A flush or a
 * close while held lets it go first. */
void chunkstore_hold(ChunkStore *s, bool held);

/* The counts, as of now. */
ChunkStoreStats chunkstore_stats(ChunkStore *s);
