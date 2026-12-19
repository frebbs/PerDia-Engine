/* =============================================================================
 * systems/chunkstore.c: the queue and the disk thread of systems/chunkstore.h
 *
 * Operation numbers ('head', 'taken', 'done', 'retired') count up for ever
 * and wrap round at 2^32; operation n lives in ops[n % CHUNKSTORE_OPS].
 * They always stand in this order, each at most CHUNKSTORE_OPS ahead of
 * 'retired':
 *     retired <= done <= taken <= head
 *     [retired, done)  finished by the thread; the owner frees them in order
 *     [done, taken)    the one the thread is working on (at most one)
 *     [taken, head)    waiting
 * so "a is before b" is (Sint32)(a - b) < 0, which holds across the wrap.
 *
 * The ring of bytes works the same way with 64-bit byte counts: an
 * operation's bytes lie at ring_head % CHUNKSTORE_BYTES when it is added (or
 * at 0, the bytes up to the ring's end skipped, when they would not fit
 * before it), and ring_tail moves past them when the operation is retired.
 * ============================================================================= */
#include "systems/chunkstore.h"

#include <SDL3/SDL.h>

typedef enum ChunkOpKind { OP_WRITE, OP_DELETE, OP_READ, OP_FILE, OP_COMPACT, OP_FLUSH, OP_LIST } ChunkOpKind;

static ChunkOp *op_at(ChunkStore *s, Uint32 n)
{
    return &s->ops[n % CHUNKSTORE_OPS];
}

/* True when operation 'a' comes before operation 'b'. */
static bool before(Uint32 a, Uint32 b)
{
    return (Sint32)(a - b) < 0;
}

/* ---- The disk thread ------------------------------------------------------------ */

/* Notes an error under the lock (the last one is kept for chunkstore_flush). */
static void note_error(ChunkStore *s, const SaveWhy *why)
{
    SDL_LockMutex(s->lock);
    SDL_strlcpy(s->error, why->text[0] != '\0' ? why->text : "a disk operation failed", sizeof s->error);
    s->shared.errors++;
    SDL_UnlockMutex(s->lock);
    SDL_Log("Chunk store %s: %s", s->folder, why->text);
}

/* Does one operation (a copy taken under the lock). Returns true when it
 * changed what a commit must make lasting. */
static bool run_op(ChunkStore *s, ChunkOp *op)
{
    SaveWhy why = { { 0 } };
    bool ok = true, wrote = false;
    switch ((ChunkOpKind)op->kind) {
    case OP_WRITE:
        ok = regions_write(&s->regions, op->cx, op->cz, s->ring + op->data_at, op->data_len, &why);
        wrote = true;
        break;
    case OP_DELETE:
        ok = regions_delete(&s->regions, op->cx, op->cz, &why);
        wrote = true;
        break;
    case OP_READ:
        op->result = regions_read(&s->regions, op->cx, op->cz, op->dst, op->cap, &why);
        ok = op->result.status != REGION_READ_IO;   /* missing or damaged is an answer, not a store error */
        break;
    case OP_FILE: {
        char path[SAVE_PATH_MAX];
        ok = SDL_snprintf(path, sizeof path, "%s/%s", s->folder, op->name) < (int)sizeof path &&
             savefs_write_whole(path, s->ring + op->data_at, op->data_len, true, &why);
        break;
    }
    case OP_COMPACT:
        ok = regions_compact_all(&s->regions, op->min_waste, &why) >= 0;
        break;
    case OP_FLUSH:
        ok = regions_commit(&s->regions, &why);
        break;
    case OP_LIST: {
        const int n = regions_list(&s->regions, op->dst, (int)op->cap, &why);
        op->result.len = n < 0 ? 0 : (size_t)n;
        op->result.status = n < 0 ? REGION_READ_IO : REGION_READ_OK;
        ok = n >= 0;
        break;
    }
    }
    if (!ok) note_error(s, &why);
    return wrote;
}

/* Commits, noting an error. */
static void commit(ChunkStore *s)
{
    SaveWhy why = { { 0 } };
    if (!regions_commit(&s->regions, &why)) note_error(s, &why);
}

/* The thread: takes operations in order, does them, commits when the queue
 * runs dry or every CHUNKSTORE_COMMIT_EVERY writes; leaves when told to stop
 * and nothing is left. */
static int SDLCALL disk_thread(void *data)
{
    ChunkStore *s = data;
    int since_commit = 0;
    for (;;) {
        SDL_LockMutex(s->lock);
        while ((s->taken == s->head || s->held) && !s->stop && (since_commit == 0 || s->held)) {
            SDL_WaitCondition(s->wake, s->lock);
        }
        if (s->taken == s->head) {   /* nothing to take: commit what was written, or leave */
            SDL_UnlockMutex(s->lock);
            if (since_commit == 0) return 0;
            commit(s);
            since_commit = 0;
            continue;
        }
        const Uint32 n = s->taken++;
        ChunkOp op = *op_at(s, n);   /* a copy: the owner may mark the slot only while it is not taken */
        SDL_UnlockMutex(s->lock);

        if (!op.superseded && run_op(s, &op)) since_commit++;
        if (op.kind == OP_FLUSH) since_commit = 0;
        if (since_commit >= CHUNKSTORE_COMMIT_EVERY) {
            commit(s);
            since_commit = 0;
        }
        const RegionsStats counts = regions_stats(&s->regions);
        SDL_LockMutex(s->lock);
        op_at(s, n)->result = op.result;
        s->shared.regions = counts;
        s->done++;
        SDL_BroadcastCondition(s->progress);
        SDL_UnlockMutex(s->lock);
    }
}

/* ---- The owner's side --------------------------------------------------------------- */

/* Frees the operations the thread has finished, in order: their bytes go
 * back to the ring and a finished read becomes an answer. */
static void retire(ChunkStore *s)
{
    SDL_LockMutex(s->lock);
    const Uint32 done = s->done;
    SDL_UnlockMutex(s->lock);
    while (s->retired != done) {
        const ChunkOp *op = op_at(s, s->retired);
        if (op->kind == OP_READ) {
            ChunkAnswer *a = &s->answers[(s->answer_first + s->answer_count) % CHUNKSTORE_ANSWERS];
            *a = (ChunkAnswer){ op->cx, op->cz, op->tag, op->dst, op->result.status, op->result.len, op->result.version };
            s->answer_count++;
        }
        s->ring_tail = op->data_end;
        s->retired++;
    }
}

/* Waits until the thread has finished operation 'n'. */
static void wait_done(ChunkStore *s, Uint32 n)
{
    SDL_LockMutex(s->lock);
    while (!before(n, s->done)) SDL_WaitCondition(s->progress, s->lock);
    SDL_UnlockMutex(s->lock);
}

/* A cleared operation at 'head' with 'len' bytes taken in the ring for it,
 * or NULL when the queue or the ring is full (nothing taken). The owner is
 * the only writer of 'head': it reads it without the lock. */
static ChunkOp *op_new(ChunkStore *s, int kind, size_t len)
{
    retire(s);
    if (s->head - s->retired >= CHUNKSTORE_OPS) return NULL;
    const Uint64 at = s->ring_head % CHUNKSTORE_BYTES;
    const Uint64 skip = at + len > CHUNKSTORE_BYTES ? CHUNKSTORE_BYTES - at : 0;
    if (s->ring_head + skip + len - s->ring_tail > CHUNKSTORE_BYTES) return NULL;
    ChunkOp *op = op_at(s, s->head);
    SDL_zerop(op);
    op->kind = kind;
    op->data_at = (size_t)((at + skip) % CHUNKSTORE_BYTES);
    op->data_len = len;
    s->ring_head += skip + len;
    op->data_end = s->ring_head;
    return op;
}

/* Hands the operation at 'head' to the thread. */
static void op_send(ChunkStore *s)
{
    SDL_LockMutex(s->lock);
    s->head++;
    SDL_SignalCondition(s->wake);
    SDL_UnlockMutex(s->lock);
}

/* op_new, waiting for room when the queue or the ring is full (for the
 * calls that wait anyway: a flush, a list). */
static ChunkOp *op_new_waiting(ChunkStore *s, int kind)
{
    ChunkOp *op;
    while ((op = op_new(s, kind, 0)) == NULL) wait_done(s, s->retired);
    return op;
}

/* The newest put or remove of chunk (cx, cz) the owner has not freed, or
 * NULL. A plain search of the queue, newest first: at most CHUNKSTORE_OPS. */
static ChunkOp *pending_for(ChunkStore *s, int cx, int cz, Uint32 *number)
{
    for (Uint32 n = s->head; n != s->retired;) {
        n--;
        ChunkOp *op = op_at(s, n);
        if ((op->kind == OP_WRITE || op->kind == OP_DELETE) && op->cx == cx && op->cz == cz) {
            *number = n;
            return op;
        }
    }
    return NULL;
}

/* A put or remove of chunk (cx, cz): the one waiting before it, if the
 * thread has not taken it, is skipped. */
static ChunkStoreResult queue_change(ChunkStore *s, int kind, int cx, int cz, const void *blob, size_t len)
{
    if (!s->made || !s->writable || len > REGION_BLOB_MAX) return CHUNKSTORE_REFUSED;
    retire(s);
    Uint32 older_n = 0;
    ChunkOp *older = pending_for(s, cx, cz, &older_n);   /* stays valid: a slot is reused only at 'head' */
    ChunkOp *op = op_new(s, kind, len);
    if (op == NULL) {
        s->busy++;
        return CHUNKSTORE_BUSY;
    }
    op->cx = cx;
    op->cz = cz;
    if (len > 0) SDL_memcpy(s->ring + op->data_at, blob, len);
    if (older != NULL && !older->superseded) {
        SDL_LockMutex(s->lock);
        if (!before(older_n, s->taken)) {   /* not taken: the thread will see the mark */
            older->superseded = true;
            s->superseded++;
        }
        SDL_UnlockMutex(s->lock);
    }
    op_send(s);
    return CHUNKSTORE_QUEUED;
}

ChunkStoreResult chunkstore_put(ChunkStore *s, int cx, int cz, const void *blob, size_t len)
{
    return queue_change(s, OP_WRITE, cx, cz, blob, len);
}

ChunkStoreResult chunkstore_remove(ChunkStore *s, int cx, int cz)
{
    return queue_change(s, OP_DELETE, cx, cz, NULL, 0);
}

/* Adds an answer to the queue of answers (room is kept by 'reads_out'). */
static void push_answer(ChunkStore *s, ChunkAnswer a)
{
    s->answers[(s->answer_first + s->answer_count) % CHUNKSTORE_ANSWERS] = a;
    s->answer_count++;
}

ChunkStoreResult chunkstore_ask(ChunkStore *s, int cx, int cz, void *dst, size_t cap, Uint64 tag)
{
    if (!s->made) return CHUNKSTORE_REFUSED;
    if (s->reads_out >= CHUNKSTORE_ANSWERS) {
        s->busy++;
        return CHUNKSTORE_BUSY;
    }
    retire(s);
    Uint32 n = 0;
    const ChunkOp *pending = pending_for(s, cx, cz, &n);
    if (pending != NULL) {   /* the newest put or remove not yet freed: it is the answer */
        ChunkAnswer a = { cx, cz, tag, dst, REGION_READ_MISSING, 0, s->regions.game_version };
        if (pending->kind == OP_WRITE) {
            a.len = pending->data_len;
            a.status = a.len > cap ? REGION_READ_TOO_SMALL : REGION_READ_OK;
            if (a.status == REGION_READ_OK && a.len > 0) SDL_memcpy(dst, s->ring + pending->data_at, a.len);
        }
        s->reads_out++;
        s->from_queue++;
        push_answer(s, a);
        return CHUNKSTORE_ANSWERED;
    }
    ChunkOp *op = op_new(s, OP_READ, 0);
    if (op == NULL) {
        s->busy++;
        return CHUNKSTORE_BUSY;
    }
    op->cx = cx;
    op->cz = cz;
    op->dst = dst;
    op->cap = cap;
    op->tag = tag;
    s->reads_out++;
    op_send(s);
    return CHUNKSTORE_QUEUED;
}

bool chunkstore_answer(ChunkStore *s, ChunkAnswer *out)
{
    if (!s->made) return false;
    retire(s);
    if (s->answer_count == 0) return false;
    *out = s->answers[s->answer_first];
    s->answer_first = (s->answer_first + 1) % CHUNKSTORE_ANSWERS;
    s->answer_count--;
    s->reads_out--;
    return true;
}

ChunkStoreResult chunkstore_put_file(ChunkStore *s, const char *name, const void *bytes, size_t len)
{
    if (!s->made || !s->writable || SDL_strchr(name, '/') != NULL || SDL_strlen(name) >= CHUNKSTORE_NAME_MAX ||
        len > CHUNKSTORE_BYTES / 2) {
        return CHUNKSTORE_REFUSED;
    }
    ChunkOp *op = op_new(s, OP_FILE, len);
    if (op == NULL) {
        s->busy++;
        return CHUNKSTORE_BUSY;
    }
    SDL_strlcpy(op->name, name, sizeof op->name);
    if (len > 0) SDL_memcpy(s->ring + op->data_at, bytes, len);
    op_send(s);
    return CHUNKSTORE_QUEUED;
}

ChunkStoreResult chunkstore_compact(ChunkStore *s, float min_waste)
{
    if (!s->made || !s->writable) return CHUNKSTORE_REFUSED;
    ChunkOp *op = op_new(s, OP_COMPACT, 0);
    if (op == NULL) {
        s->busy++;
        return CHUNKSTORE_BUSY;
    }
    op->min_waste = min_waste;
    op_send(s);
    return CHUNKSTORE_QUEUED;
}

bool chunkstore_flush(ChunkStore *s, SaveWhy *why)
{
    if (!s->made) return true;
    chunkstore_hold(s, false);
    (void)op_new_waiting(s, OP_FLUSH);
    const Uint32 n = s->head;
    op_send(s);
    wait_done(s, n);
    retire(s);
    SDL_LockMutex(s->lock);
    const bool ok = s->error[0] == '\0';
    if (!ok) savefs_why(why, "%s", s->error);
    s->error[0] = '\0';
    SDL_UnlockMutex(s->lock);
    return ok;
}

int chunkstore_list(ChunkStore *s, RegionsPos *out, int cap, SaveWhy *why)
{
    if (!s->made) return -1;
    chunkstore_hold(s, false);
    ChunkOp *op = op_new_waiting(s, OP_LIST);
    op->dst = out;
    op->cap = (size_t)SDL_max(cap, 0);
    const Uint32 n = s->head;
    op_send(s);
    wait_done(s, n);
    const RegionRead got = op_at(s, n)->result;   /* read before retire frees the slot for reuse */
    retire(s);
    if (got.status != REGION_READ_OK) {
        savefs_why(why, "the list of chunks could not be read");
        return -1;
    }
    return (int)got.len;
}

void chunkstore_hold(ChunkStore *s, bool held)
{
    if (!s->made) return;
    SDL_LockMutex(s->lock);
    s->held = held;
    SDL_SignalCondition(s->wake);
    SDL_UnlockMutex(s->lock);
}

ChunkStoreStats chunkstore_stats(ChunkStore *s)
{
    ChunkStoreStats st;
    SDL_zero(st);
    if (!s->made) return st;
    retire(s);
    SDL_LockMutex(s->lock);
    st = s->shared;
    SDL_UnlockMutex(s->lock);
    st.ops_waiting = (int)(s->head - s->retired);
    st.bytes_waiting = (size_t)(s->ring_head - s->ring_tail);
    st.answers_waiting = s->answer_count;
    st.superseded = s->superseded;
    st.busy = s->busy;
    st.answered_from_queue = s->from_queue;
    return st;
}

/* ---- Opening and closing ------------------------------------------------------------- */

/* Frees what open made (each may be missing), then zeroes the store. */
static void release(ChunkStore *s)
{
    if (s->regions.made) regions_close(&s->regions);
    if (s->wake != NULL) SDL_DestroyCondition(s->wake);
    if (s->progress != NULL) SDL_DestroyCondition(s->progress);
    if (s->lock != NULL) SDL_DestroyMutex(s->lock);
    SDL_free(s->ring);
    SDL_zerop(s);
}

bool chunkstore_open(ChunkStore *s, const char *folder, const char *game, Uint32 game_version, bool writable, SaveWhy *why)
{
    SDL_zerop(s);
    SDL_strlcpy(s->folder, folder, sizeof s->folder);
    s->writable = writable;
    if (!regions_open(&s->regions, folder, game, game_version, writable, why)) return false;
    s->ring = SDL_malloc(CHUNKSTORE_BYTES);
    s->lock = SDL_CreateMutex();
    s->wake = SDL_CreateCondition();
    s->progress = SDL_CreateCondition();
    if (s->ring == NULL || s->lock == NULL || s->wake == NULL || s->progress == NULL) {
        savefs_why(why, "the chunk store could not be made: %s", SDL_GetError());
        release(s);
        return false;
    }
    s->thread = SDL_CreateThread(disk_thread, "chunkstore", s);
    if (s->thread == NULL) {
        savefs_why(why, "the chunk store's thread could not be started: %s", SDL_GetError());
        release(s);
        return false;
    }
    s->made = true;
    return true;
}

void chunkstore_close(ChunkStore *s)
{
    if (!s->made) return;
    SaveWhy why = { { 0 } };
    if (!chunkstore_flush(s, &why)) SDL_Log("Chunk store %s: closed after an error: %s", s->folder, why.text);
    SDL_LockMutex(s->lock);
    s->stop = true;
    SDL_SignalCondition(s->wake);
    SDL_UnlockMutex(s->lock);
    SDL_WaitThread(s->thread, NULL);   /* after this the Regions are the owner's again */
    release(s);
}
