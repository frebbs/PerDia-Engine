/* =============================================================================
 * physics/block3d_stream_work.c: the streamer's machinery (works, jobs, the
 * store's answers) and a column's life in the grid (load, evict, unload, save)
 *
 * The stages of a work and who touches it are in block3d_stream_internal.h.
 * The one job a work runs, work_run, reads only its work and its worker's
 * draft: it checks a blob the store gave, or (none, or damaged) generates
 * the column, packs it and checks it, so the main thread can load it with
 * block3_column_load_seen in a few microseconds. Its result is the same bits
 * whichever thread runs it and whenever: the generator is a pure function of
 * the seed and the position, the pack and the check are pure functions of
 * the cells.
 *
 * Why waiting cannot deadlock: a due column's work is waited for only in
 * these ways, none of which needs the main thread to move: a store read is
 * flushed (the store's own thread answers it, or the store in memory at
 * once); a job not yet started is taken back (jobs_cancel) and run here; a
 * job started is finished by its worker, which needs nothing from the main
 * thread (work_run takes no lock and calls nothing but pure functions).
 *
 * Ownership: nothing allocated here; the works, buffers and drafts are the
 * stream's.
 * ============================================================================= */

#include "physics/block3d_stream_internal.h"

#include <SDL3/SDL.h>

/* A store answer's tag: the work's index and its generation. */
static Uint64 tag_of(const Block3Stream *s, const Block3StreamWork *w)
{
    return ((Uint64)w->generation << 16) | (Uint64)(w - s->works);
}

/* Generates w's column into the draft, packs it into w's buffer and checks it. */
static void work_generate(Block3StreamWork *w, Block3Draft *d, int worker)
{
    block3_draft_begin(d, &w->grid, w->cx, w->cz);
    if (w->delay != NULL) w->delay(w->cx, w->cz, worker);
    w->generate(w->params, w->seed, d);
    w->len = block3_draft_pack(d, false, w->buf, w->cap);
    w->too_big = w->len == 0;
    if (!w->too_big) (void)block3_blob_check_seen(w->buf, w->len, &w->seen);
}

/* THE JOB (a JobFn; also run on the main thread when nobody started it). */
static void work_run(void *data, int worker)
{
    Block3StreamWork *w = data;
    w->damaged = w->too_big = false;
    if (w->from_store) {
        const Block3Load ok = block3_blob_check_seen(w->buf, w->len, &w->seen);
        const Block3BlobInfo *i = &w->seen.info;
        if (ok == BLOCK3_LOADED && i->cx == w->cx && i->cz == w->cz && i->y_min == w->grid.y_min && i->sections == w->grid.sections) {
            if (w->delay != NULL) w->delay(w->cx, w->cz, worker);
            return;
        }
        w->damaged = true;   /* not this column's whole blob: make it from the seed */
    }
    work_generate(w, &w->drafts[worker], worker);
}

/* After its job: READY, or BIG. */
static void work_done(Block3StreamWork *w)
{
    w->stage = w->too_big ? WORK_BIG : WORK_READY;
}

static void work_free(Block3StreamWork *w)
{
    w->stage = WORK_FREE;
    w->abandoned = false;
    w->generation++;
}

/* Hands w's job to the queue, or runs it here (no queue). */
static void work_job(Block3Stream *s, Block3StreamWork *w)
{
    Jobs *q = s->cfg.jobs;
    if (q == NULL || !q->made) {
        work_run(w, s->draft_count - 1);
        s->machinery.inline_runs++;
        work_done(w);
        return;
    }
    Uint32 running = 0;   /* the streamer's jobs in the queue now: at most BLOCK3_STREAM_JOBS */
    for (Uint32 i = 0; i <= s->cfg.works; i++) running += s->works[i].stage == WORK_JOB;
    const int slot = running < BLOCK3_STREAM_JOBS ? jobs_add(q, work_run, w) : -1;
    if (slot < 0) {
        w->stage = WORK_JOB_WAIT;
        s->machinery.jobs_full++;
        return;
    }
    w->stage = WORK_JOB;
    w->job = slot;
    if (jobs_state(q, slot) == JOB_DONE) {   /* a queue of 0 workers ran it inside jobs_add */
        jobs_release(q, slot);
        work_done(w);
    }
}

Block3StreamWork *b3s_work_of(Block3Stream *s, Sint32 cx, Sint32 cz)
{
    for (Uint32 i = 0; i <= s->cfg.works; i++) {
        Block3StreamWork *w = &s->works[i];
        if (w->stage != WORK_FREE && !w->abandoned && w->cx == cx && w->cz == cz) return w;
    }
    return NULL;
}

bool b3s_work_start(Block3Stream *s, Block3StreamWork *w, Sint32 cx, Sint32 cz)
{
    w->cx = cx;
    w->cz = cz;
    w->from_store = w->store_damaged = false;
    w->len = 0;
    w->abandoned = false;
    const Block3Store *st = s->cfg.store;
    if (st != NULL) {
        const Block3StoreResult r = st->ask(st->self, cx, cz, w->buf, w->cap, tag_of(s, w));
        if (r == BLOCK3_STORE_BUSY) return false;
        if (r != BLOCK3_STORE_REFUSED) {
            w->stage = WORK_ASK;
            return true;
        }
    }
    work_job(s, w);   /* no store: generate */
    return true;
}

void b3s_work_abandon(Block3Stream *s, Block3StreamWork *w)
{
    s->machinery.cancelled++;
    if (w->stage == WORK_JOB && jobs_cancel(s->cfg.jobs, w->job)) work_free(w);   /* taken back before it ran */
    else if (w->stage == WORK_ASK || w->stage == WORK_JOB) w->abandoned = true;   /* freed when given back */
    else work_free(w);
}

/* One answer from the store, to its work. */
static void take_answer(Block3Stream *s, const Block3StoreAnswer *a)
{
    const Uint32 index = (Uint32)(a->tag & 0xFFFFu);
    if (index > s->cfg.works) return;
    Block3StreamWork *w = &s->works[index];
    if (w->stage != WORK_ASK || (Uint32)(a->tag >> 16) != w->generation) return;   /* an old answer */
    if (w->abandoned) {
        work_free(w);
        return;
    }
    w->from_store = a->found == BLOCK3_STORE_FOUND;
    w->len = w->from_store ? a->len : 0;
    if (a->found == BLOCK3_STORE_FOUND) s->machinery.store_reads++;
    w->store_damaged = a->found == BLOCK3_STORE_DAMAGED;
    if (a->found == BLOCK3_STORE_TOO_SMALL) {
        w->stage = WORK_BIG;   /* read again into the main thread's big buffer when due */
        return;
    }
    work_job(s, w);
}

/* A work back from its job (DONE): released, then READY, BIG or freed. */
static void take_job(Block3Stream *s, Block3StreamWork *w)
{
    jobs_release(s->cfg.jobs, w->job);
    s->machinery.jobs_run++;
    if (w->abandoned) work_free(w);
    else work_done(w);
}

void b3s_collect(Block3Stream *s)
{
    const Block3Store *st = s->cfg.store;
    Block3StoreAnswer a;
    while (st != NULL && st->answer(st->self, &a)) take_answer(s, &a);
    for (Uint32 i = 0; i <= s->cfg.works; i++) {
        Block3StreamWork *w = &s->works[i];
        if (w->stage == WORK_JOB && jobs_state(s->cfg.jobs, w->job) == JOB_DONE) take_job(s, w);
        else if (w->stage == WORK_JOB_WAIT) work_job(s, w);
    }
}

/* STRICT: makes w READY, here and now. */
static void work_wait(Block3Stream *s, Block3StreamWork *w)
{
    const Block3Store *st = s->cfg.store;
    for (int tries = 0; w->stage == WORK_ASK; tries++) {   /* the store's read: flush, then collect */
        if (tries == 0) (void)st->flush(st->self);
        Block3StoreAnswer a;
        bool any = false;
        while (st->answer(st->self, &a)) {
            take_answer(s, &a);
            any = true;
        }
        if (!any && tries > 0) {   /* a store that never answers: make it from the seed */
            SDL_Log("block3_stream: the store did not answer for column (%d, %d) after a flush", (int)w->cx, (int)w->cz);
            w->generation++;     /* its answer, if it ever comes, is old now */
            work_job(s, w);
        }
    }
    if (w->stage == WORK_JOB_WAIT) work_job(s, w);
    if (w->stage == WORK_JOB) {
        if (jobs_cancel(s->cfg.jobs, w->job)) {   /* nobody had started it: run it here */
            work_run(w, s->draft_count - 1);
            s->machinery.inline_runs++;
            work_done(w);
        } else {
            while (jobs_state(s->cfg.jobs, w->job) != JOB_DONE) SDL_DelayNS(20000);   /* a worker has it: a fraction of a millisecond */
            take_job(s, w);
        }
    }
    if (w->stage == WORK_JOB_WAIT) {   /* the queue was still full: here, then */
        work_run(w, s->draft_count - 1);
        s->machinery.inline_runs++;
        work_done(w);
    }
}

Block3StreamWork *b3s_work_finish(Block3Stream *s, Sint32 cx, Sint32 cz)
{
    Block3StreamWork *w = b3s_work_of(s, cx, cz);
    if (w != NULL && w->stage == WORK_READY) return w;
    const Uint64 t0 = SDL_GetTicksNS();
    s->machinery.waits++;
    if (w != NULL) work_wait(s, w);
    if (w != NULL && w->stage == WORK_BIG) {   /* too big for its buffer: again, in the main work's */
        work_free(w);
        w = NULL;
    }
    if (w == NULL) {
        w = b3s_main_work(s);
        work_free(w);
        if (!b3s_work_start(s, w, cx, cz)) {   /* the store was busy: flush it and ask again */
            (void)s->cfg.store->flush(s->cfg.store->self);
            if (!b3s_work_start(s, w, cx, cz)) work_job(s, w);   /* still busy: make it from the seed */
        }
        work_wait(s, w);
    }
    s->machinery.wait_ns += SDL_GetTicksNS() - t0;
    return w;
}

/* ---- A column's life in the grid ---------------------------------------------------- */

/* The loaded column farthest from every point (ties: the larger cz, then
 * cx), farther than 'than'; -1 when none is. Pins are not looked at: they
 * are job timing, and the choice must not be (see the header's rule). */
static Sint32 farthest(const Block3Stream *s, const Block3Grid *g, Uint64 than)
{
    Sint32 best = -1;
    Uint64 best_d = 0;
    for (Uint32 slot = 0; slot < g->cfg.columns; slot++) {
        const Block3Column *c = block3_column(g, slot);
        if (c == NULL) continue;
        const Uint64 d = b3s_priority(s, c->cx, c->cz);
        if (d <= than) continue;
        const Block3Column *b = best < 0 ? NULL : block3_column(g, (Uint32)best);
        if (b == NULL || d > best_d || (d == best_d && (c->cz > b->cz || (c->cz == b->cz && c->cx > b->cx)))) {
            best = (Sint32)slot;
            best_d = d;
        }
    }
    return best;
}

/* The bit mask of loaded neighbours of (cx, cz): bit (dz + 1) * 3 + dx + 1. */
static Uint32 near_mask(const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    Uint32 m = 0;
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (block3_find(g, cx + dx, cz + dz) >= 0) m |= 1u << ((dz + 1) * 3 + dx + 1);
        }
    }
    return m;
}

/* The hooks after (cx, cz) was loaded: loaded, then whole for it and for
 * each neighbour it made whole (in the order dz, dx from -1). */
static void hooks_loaded(Block3Stream *s, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    for (Uint32 h = 0; h < s->hook_count; h++) {
        if (s->hooks[h].loaded != NULL) s->hooks[h].loaded(s->hooks[h].user, g, cx, cz, slot, near_mask(g, cx, cz));
    }
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            const Sint32 n = block3_find(g, cx + dx, cz + dz);
            if (n < 0 || near_mask(g, cx + dx, cz + dz) != 0x1FFu) continue;
            for (Uint32 h = 0; h < s->hook_count; h++) {
                if (s->hooks[h].whole != NULL) s->hooks[h].whole(s->hooks[h].user, g, cx + dx, cz + dz, (Uint32)n);
            }
        }
    }
}

/* Frees the pool until 'pages' pages and a slot are there, by evicting
 * columns farther than 'd'. False when it could not. */
static bool make_room(Block3Stream *s, Block3Grid *g, Uint32 pages, Uint64 d)
{
    while (g->columns_live >= g->cfg.columns || g->pages_free < pages) {
        const Sint32 victim = farthest(s, g, d);
        if (victim < 0 || !b3s_unload(s, g, (Uint32)victim)) return false;
        s->state.evicted++;
    }
    return true;
}

bool b3s_load(Block3Stream *s, Block3Grid *g, Block3StreamWork *w)
{
    const Sint32 cx = w->cx, cz = w->cz;
    if (!make_room(s, g, w->seen.info.pages, b3s_priority(s, cx, cz))) {
        s->state.refused++;
        return false;
    }
    Block3Load ok = block3_column_load_seen(g, w->buf, w->len, &w->seen);
    if (ok == BLOCK3_WRONG_SHAPE || ok == BLOCK3_BAD_BLOB || ok == BLOCK3_WRONG_VERSION) {   /* (checked on the job: not expected) */
        s->state.damaged++;
        work_generate(w, &s->drafts[s->draft_count - 1], s->draft_count - 1);
        ok = w->too_big ? BLOCK3_BAD_BLOB : block3_column_load_seen(g, w->buf, w->len, &w->seen);
    }
    if (ok != BLOCK3_LOADED) {
        if (ok == BLOCK3_NO_ROOM) s->state.refused++;
        else SDL_Log("block3_stream: column (%d, %d) not loaded (%d)", (int)cx, (int)cz, (int)ok);
        if (ok != BLOCK3_NO_ROOM) work_free(w);
        return false;
    }
    const Uint32 slot = (Uint32)block3_find(g, cx, cz);
    if (w->damaged || w->store_damaged) s->state.damaged++;   /* counted at the load, a tick every run agrees on */
    s->saved_at[slot] = g->epoch;   /* edits from now on (stamped this epoch or later) are unsaved */
    s->state.loaded++;
    work_free(w);
    b3s_request_remove(s, cx, cz);
    hooks_loaded(s, g, cx, cz, slot);
    return true;
}

void b3s_save_slot(Block3Stream *s, Block3Grid *g, Uint32 slot)
{
    const Block3Store *st = s->cfg.store;
    const Block3Column *c = block3_column(g, slot);
    if (st == NULL || c == NULL) return;
    const size_t n = block3_column_save_slot(g, slot, s->save_blob, BLOCK3_BLOB_MAX(s->grid.sections));
    Block3StoreResult r = st->put(st->self, c->cx, c->cz, s->save_blob, n);
    for (int tries = 0; r == BLOCK3_STORE_BUSY && tries < 3; tries++) {   /* full: let it write, then again */
        s->machinery.store_busy++;
        (void)st->flush(st->self);
        r = st->put(st->self, c->cx, c->cz, s->save_blob, n);
    }
    if (r != BLOCK3_STORE_QUEUED) {
        SDL_Log("block3_stream: the store would not keep column (%d, %d): its edits are lost", (int)c->cx, (int)c->cz);
        return;
    }
    s->state.saved++;
    s->saved_at[slot] = block3_mark(g) + 1u;   /* edits before are stamped at most the mark, after it at least one more */
}

bool b3s_unload(Block3Stream *s, Block3Grid *g, Uint32 slot)
{
    const Block3Column *c = block3_column(g, slot);
    if (c == NULL) return false;
    const Sint32 cx = c->cx, cz = c->cz;
    for (Uint32 h = s->hook_count; h-- > 0;) {
        if (s->hooks[h].unloading != NULL) s->hooks[h].unloading(s->hooks[h].user, g, cx, cz, slot);
    }
    if (block3_stream_dirty(s, g, slot)) b3s_save_slot(s, g, slot);
    if (!block3_column_unload(g, cx, cz)) {
        s->state.pinned_unloads++;
        return false;
    }
    s->state.unloaded++;
    return true;
}

void b3s_works_drain(Block3Stream *s)
{
    const Block3Store *st = s->cfg.store;
    for (Uint32 i = 0; i <= s->cfg.works; i++) {
        Block3StreamWork *w = &s->works[i];
        if (w->stage == WORK_JOB && !jobs_cancel(s->cfg.jobs, w->job)) {
            while (jobs_state(s->cfg.jobs, w->job) != JOB_DONE) SDL_DelayNS(20000);
            jobs_release(s->cfg.jobs, w->job);
        }
        if (w->stage == WORK_ASK) w->abandoned = true;
        else work_free(w);
    }
    if (st == NULL) return;
    (void)st->flush(st->self);   /* the store's answers name our buffers: take them all before they go */
    Block3StoreAnswer a;
    while (st->answer(st->self, &a)) take_answer(s, &a);
}
