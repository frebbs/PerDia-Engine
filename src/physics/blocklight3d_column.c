/* =============================================================================
 * physics/blocklight3d_column.c: a column's OWN light (from its own cells,
 * its neighbours taken as dark), on a job or on the main thread, and the
 * fixed tick it goes into the light
 *
 * The work is done in a SCRATCH, laid out as
 *
 *     Uint16 info[4096]   the kinds' packed numbers, copied in before a job starts
 *     Uint16 top[256]     the column heights it finds
 *     Uint16 cell[N]      the column's cells, unpacked (N = sections * 4096)
 *     Uint8  light[N]     the light it works out, a byte a cell
 *     Uint8  queued[N]    1 while a cell is in the queue (so it is in it once)
 *     Uint32 queue[N]     the flood fill's queue: a ring of N (it never holds more)
 *
 * so the fill indexes plain arrays (no section look-ups), and a job touches
 * only its column (pinned) and its scratch. bl3_column_compute is a pure
 * function of the column's cells and the kinds: on any thread, at any time,
 * it gives the same bytes. When they go in is decided on the main thread
 * alone (bl3_apply_due, at the column's 'due' tick), which is what keeps the
 * light the same with any number of workers.
 *
 * Ownership: the work and its scratch are the caller's; a job borrows its
 * record and its scratch from the work until the main thread takes the
 * result (or drops it) and releases the job's slot.
 * ============================================================================= */

#include "physics/blocklight3d_internal.h"

#include <SDL3/SDL.h>

enum { RETRY_TICKS = 30 };   /* a column put off for want of pages is tried again this many ticks later */

/* The parts of a scratch (the layout above). */
typedef struct Scratch {
    Uint16 *info, *top, *cell;
    Uint8  *light, *queued;
    Uint32 *queue;
    Uint32  n, kinds, height;
    Uint32  head, count;   /* the queue: a ring */
} Scratch;

static Scratch scratch_of(Uint8 *bytes, Uint32 sections, Uint32 kinds)
{
    Scratch s;
    s.n = sections * BLOCK3_SECTION_CELLS;
    s.kinds = kinds;
    s.height = sections * BLOCK3_EDGE;
    s.info = (Uint16 *)(void *)bytes;
    s.top = (Uint16 *)(void *)(bytes + 8192);
    s.cell = (Uint16 *)(void *)(bytes + 8704);
    s.light = bytes + 8704 + (size_t)s.n * 2u;
    s.queued = s.light + s.n;
    s.queue = (Uint32 *)(void *)(bytes + 8704 + (size_t)s.n * 4u);
    s.head = s.count = 0;
    return s;
}

static Uint32 info_at(const Scratch *s, Uint32 idx)
{
    const Uint32 k = block3_kind_of(s->cell[idx]);
    return k < s->kinds ? s->info[k] : BL3_BLOCKED;
}

static void enqueue(Scratch *s, Uint32 idx)
{
    if (s->queued[idx]) return;
    s->queued[idx] = 1;
    Uint32 at = s->head + s->count;
    if (at >= s->n) at -= s->n;
    s->queue[at] = idx;
    s->count++;   /* never more than n: each cell is in the queue once at most */
}

/* One channel's flood fill inside the column, from what is in the queue. */
static void fill(Scratch *s, Uint32 ch)
{
    while (s->count > 0) {
        const Uint32 idx = s->queue[s->head];
        if (++s->head == s->n) s->head = 0;
        s->count--;
        s->queued[idx] = 0;
        const Uint32 v = bl3_chan(s->light[idx], ch);
        if (v <= 1) continue;
        const Uint32 x = idx & 15u, z = (idx >> 4) & 15u, Y = idx >> 8;
        Uint32 next[6];
        int count = 0;
        if (x > 0) next[count++] = idx - 1;
        if (x < 15) next[count++] = idx + 1;
        if (z > 0) next[count++] = idx - 16;
        if (z < 15) next[count++] = idx + 16;
        if (Y > 0) next[count++] = idx - 256;
        if (Y + 1 < s->height) next[count++] = idx + 256;
        for (int k = 0; k < count; k++) {
            const Uint32 n = next[k], info = info_at(s, n), cost = bl3_cost(info);
            if (bl3_blocked(info) || cost >= v || bl3_chan(s->light[n], ch) >= v - cost) continue;
            s->light[n] = bl3_with(s->light[n], ch, v - cost);
            enqueue(s, n);
        }
    }
}

/* The column heights: for each (x, z) the lowest cell from which every cell
 * up is clear; a whole section of one clear value is passed at once. */
static void find_tops(Scratch *s, const bool all_beam[BLOCK3_MAX_SECTIONS])
{
    for (Uint32 c = 0; c < 256; c++) {
        Uint32 Y = s->height;
        while (Y > 0) {
            if ((Y & 15u) == 0 && all_beam[(Y - 1) >> 4]) {
                Y -= 16;
                continue;
            }
            if ((info_at(s, ((Y - 1) << 8) | c) & BL3_BEAM) == 0) break;
            Y--;
        }
        s->top[c] = (Uint16)Y;
    }
}

/* The sky: open cells 15, the top layer's other clear cells 15 - cost, and
 * the edges of the open air in the queue; then the fill. */
static void sky(Scratch *s)
{
    Uint32 lowest = s->height;
    for (Uint32 c = 0; c < 256; c++) lowest = SDL_min(lowest, s->top[c]);
    for (Uint32 Y = lowest; Y < s->height; Y++) {
        for (Uint32 c = 0; c < 256; c++) {
            if (Y >= s->top[c]) s->light[(Y << 8) | c] = BLOCKLIGHT3_BYTE(15, 0);
        }
    }
    for (Uint32 c = 0; c < 256; c++) {
        const Uint32 top = s->top[c], x = c & 15u, z = c >> 4;
        if (top == s->height) {   /* not open: the top cell still sees the sky above the world */
            const Uint32 idx = ((s->height - 1u) << 8) | c, info = info_at(s, idx);
            if (!bl3_blocked(info)) {
                s->light[idx] = BLOCKLIGHT3_BYTE(15u - bl3_cost(info), 0);
                enqueue(s, idx);
            }
            continue;
        }
        if (top > 0) enqueue(s, (top << 8) | c);   /* down into the cell under the open air */
        const int nx[4] = { (int)x - 1, (int)x + 1, (int)x, (int)x }, nz[4] = { (int)z, (int)z, (int)z - 1, (int)z + 1 };
        for (int k = 0; k < 4; k++) {   /* sideways into a neighbour whose open air starts higher */
            if (nx[k] < 0 || nx[k] > 15 || nz[k] < 0 || nz[k] > 15) continue;
            const Uint32 other = s->top[(Uint32)nz[k] * 16u + (Uint32)nx[k]];
            for (Uint32 Y = top; Y < other; Y++) enqueue(s, (Y << 8) | c);
        }
    }
    fill(s, BL3_SKY);
}

/* The block light: every cell that gives light off, then the fill. */
static void glow(Scratch *s, const bool dark[BLOCK3_MAX_SECTIONS])
{
    for (Uint32 i = 0; i < s->n; i++) {
        if ((i & 4095u) == 0 && dark[i >> 12]) {   /* a section of one kind that gives no light */
            i += 4095u;
            continue;
        }
        const Uint32 e = bl3_emit(info_at(s, i));
        if (e == 0) continue;
        s->light[i] = bl3_with(s->light[i], BL3_BLOCK, e);
        enqueue(s, i);
    }
    fill(s, BL3_BLOCK);
}

void bl3_column_compute(const Block3Grid *g, Uint32 slot, Uint32 sections, Uint32 kinds, Uint8 *scratch)
{
    Scratch s = scratch_of(scratch, sections, kinds);
    bool all_beam[BLOCK3_MAX_SECTIONS], dark[BLOCK3_MAX_SECTIONS];
    for (Uint32 sy = 0; sy < sections; sy++) {
        const Block3Section *sec = b3_csection_at(g, slot, sy);
        b3_read(g, sec, &s.cell[(size_t)sy * BLOCK3_SECTION_CELLS]);
        const Uint32 k = block3_kind_of(sec->palette[0]), info = k < kinds ? s.info[k] : BL3_BLOCKED;
        all_beam[sy] = sec->bits == 0 && (info & BL3_BEAM) != 0;
        dark[sy] = sec->bits == 0 && bl3_emit(info) == 0;
    }
    SDL_memset(s.light, 0, s.n);
    SDL_memset(s.queued, 0, s.n);
    find_tops(&s, all_beam);
    sky(&s);
    glow(&s, dark);
}

bool bl3_column_apply(BlockLight3 *L, const Block3Grid *g, Uint32 slot, const Uint8 *scratch)
{
    (void)g;
    const Uint32 sections = L->cfg.sections;
    const Uint8 *light = scratch + 8704 + (size_t)sections * BLOCK3_SECTION_CELLS * 2u;
    bool one[BLOCK3_MAX_SECTIONS];
    Uint32 need = 0;
    for (Uint32 sy = 0; sy < sections; sy++) {
        const Uint8 *p = light + (size_t)sy * BLOCK3_SECTION_CELLS;
        one[sy] = SDL_memcmp(p, p + 1, BLOCK3_SECTION_CELLS - 1u) == 0;   /* each byte equals the next: all one */
        need += !one[sy];
    }
    if (L->pages_free < need + L->cfg.reserve) return false;
    BlockLight3Column *col = &bl3_columns(L)[slot];
    for (Uint32 sy = 0; sy < sections; sy++) {
        const Uint8 *p = light + (size_t)sy * BLOCK3_SECTION_CELLS;
        BlockLight3Section *s = bl3_section(L, slot, sy);
        const Uint64 w = bl3_section_weight(col->cx, col->cz, sy);
        if (one[sy]) {
            s->page = BLOCKLIGHT3_UNIFORM;
            s->uniform = p[0];
            s->hash = bl3_uniform_hash(p[0], w);
        } else {
            s->page = bl3_free(L)[--L->pages_free];
            SDL_memcpy(bl3_page(L, s->page), p, BLOCKLIGHT3_PAGE_BYTES);
            s->hash = bl3_page_hash(p, w);
        }
        L->hash += s->hash;
    }
    SDL_memcpy(col->top, scratch + 8192, sizeof col->top);
    return true;
}

/* ---- The work and its jobs --------------------------------------------------------- */

bool blocklight3_work_init(BlockLight3Work *w, Jobs *jobs, void *scratch, size_t bytes, Uint32 sections)
{
    SDL_zerop(w);
    const size_t per = BLOCKLIGHT3_SCRATCH_BYTES(sections);
    if (scratch == NULL || sections < 1 || sections > BLOCK3_MAX_SECTIONS || bytes < per || ((size_t)scratch & 7u) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "blocklight3_work_init: the scratch is too small (%zu of %zu bytes)", bytes, per);
        return false;
    }
    w->jobs = jobs;
    w->scratch = scratch;
    w->scratch_bytes = per;
    w->sections = sections;
    w->count = jobs != NULL ? (Uint32)SDL_min(bytes / per - 1u, (size_t)BLOCKLIGHT3_JOBS) : 0u;
    for (Uint32 k = 0; k < BLOCKLIGHT3_JOBS; k++) {
        w->job[k].jobs_slot = -1;
        w->job[k].scratch = k < w->count ? w->scratch + (size_t)(k + 1u) * per : NULL;
    }
    return true;
}

/* The job: a column's own light, into its scratch. */
static void light_job(void *data, int worker)
{
    (void)worker;
    BlockLight3Job *j = data;
    if (j->delay_ns > 0) SDL_DelayNS(j->delay_ns);
    bl3_column_compute(j->grid, j->slot, j->sections, j->kinds, j->scratch);
}

/* Ends a busy job: cancelled if it has not started, else waited for; its
 * Jobs slot released and its column unpinned. True when its result is there. */
static bool end_job(BlockLight3Work *w, Block3Grid *g, BlockLight3Job *j)
{
    bool ran = false;
    if (jobs_state(w->jobs, j->jobs_slot) != JOB_WAITING || !jobs_cancel(w->jobs, j->jobs_slot)) {
        /* It is running: wait for THIS job alone, looking every 20 us (jobs_wait would wait for every job of
         * the queue, a streamer's too when the queue is shared). A column's light takes a few hundred us. */
        while (jobs_state(w->jobs, j->jobs_slot) == JOB_RUNNING || jobs_state(w->jobs, j->jobs_slot) == JOB_WAITING) {
            SDL_DelayNS(20000);
        }
        ran = jobs_state(w->jobs, j->jobs_slot) == JOB_DONE;
        jobs_release(w->jobs, j->jobs_slot);
    }
    block3_unpin(g, j->slot);
    j->busy = false;
    j->jobs_slot = -1;
    return ran;
}

void blocklight3_work_finish(BlockLight3Work *w, Block3Grid *g)
{
    for (Uint32 k = 0; k < w->count; k++) {
        if (w->job[k].busy) (void)end_job(w, g, &w->job[k]);
    }
}

void bl3_drop_job(BlockLight3Work *w, Block3Grid *g, Uint32 slot)
{
    if (w == NULL) return;
    for (Uint32 k = 0; k < w->count; k++) {
        if (w->job[k].busy && w->job[k].slot == slot) (void)end_job(w, g, &w->job[k]);
    }
}

void blocklight3_work_hold(BlockLight3Work *w, Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 slot = block3_find(g, cx, cz);
    if (slot >= 0) bl3_drop_job(w, g, (Uint32)slot);
}

void bl3_dispatch(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 slot)
{
    if (w == NULL || w->jobs == NULL || w->sections != L->cfg.sections) return;
    BlockLight3Job *j = NULL;
    for (Uint32 k = 0; k < w->count && j == NULL; k++) {
        if (!w->job[k].busy) j = &w->job[k];
    }
    if (j == NULL) return;   /* every job is busy: worked out on the main thread when due */
    const BlockLight3Column *col = &bl3_ccolumns(L)[slot];
    SDL_memcpy(j->scratch, bl3_cinfo(L), sizeof(Uint16) * L->cfg.kinds);
    j->grid = g;
    j->slot = slot;
    j->cx = col->cx;
    j->cz = col->cz;
    j->edit_seen = col->edit_seen;
    j->sections = L->cfg.sections;
    j->kinds = L->cfg.kinds;
    w->test_counter = w->test_counter * 1103515245u + 12345u;
    j->delay_ns = w->test_delay_ns > 0 ? (w->test_counter >> 8) % w->test_delay_ns : 0;
    block3_pin(g, slot);
    j->jobs_slot = jobs_add(w->jobs, light_job, j);
    if (j->jobs_slot < 0) {   /* the queue is full: worked out on the main thread when due */
        block3_unpin(g, slot);
        return;
    }
    j->busy = true;
}

/* The result of column 'slot''s job, if it ran and its cells did not change since; NULL otherwise. */
static const Uint8 *take_job(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 slot)
{
    if (w == NULL) return NULL;
    const BlockLight3Column *col = &bl3_ccolumns(L)[slot];
    for (Uint32 k = 0; k < w->count; k++) {
        BlockLight3Job *j = &w->job[k];
        if (!j->busy || j->slot != slot) continue;
        const bool same = j->cx == col->cx && j->cz == col->cz && j->edit_seen == col->edit_seen;
        const bool ran = end_job(w, g, j);
        return (ran && same && block3_column(g, slot)->edit_version == j->edit_seen) ? j->scratch : NULL;
    }
    return NULL;
}

/* Column 'slot' takes its light now (it is due). */
static void apply_one(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 slot)
{
    BlockLight3Column *col = &bl3_columns(L)[slot];
    const Uint8 *result = take_job(L, w, g, slot);
    const bool from_job = result != NULL;
    if (!from_job) {   /* no job, not started, or the column changed: work it out here */
        Uint8 *mine = w != NULL ? w->scratch : NULL;
        if (mine == NULL || w->sections != L->cfg.sections) return;   /* no scratch: nothing can be done (logged at init) */
        SDL_memcpy(mine, bl3_cinfo(L), sizeof(Uint16) * L->cfg.kinds);
        bl3_column_compute(g, slot, L->cfg.sections, L->cfg.kinds, mine);
        result = mine;
    }
    if (!bl3_column_apply(L, g, slot, result)) {
        if ((col->flags & BLOCKLIGHT3_PUT_OFF) == 0) L->refused_columns++;
        col->flags |= BLOCKLIGHT3_PUT_OFF;
        col->due = L->tick + RETRY_TICKS;
        col->edit_seen = block3_column(g, slot)->edit_version;
        bl3_dispatch(L, w, g, slot);
        return;
    }
    if (from_job) L->job_columns++;
    else L->inline_columns++;
    col->state = BLOCKLIGHT3_LIT;
    col->flags &= ~(Uint32)BLOCKLIGHT3_PUT_OFF;
    col->join = 0;
    L->columns_waiting--;
    L->columns_lit++;
    L->joins_waiting++;
    L->join_from = SDL_min(L->join_from, slot);
    bl3_stamp_column(L, g, slot);
}

void bl3_apply_due(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g)
{
    if (L->columns_waiting == 0) return;
    for (Uint32 slot = 0; slot < L->cfg.columns; slot++) {
        const BlockLight3Column *col = &bl3_ccolumns(L)[slot];
        if (col->state == BLOCKLIGHT3_WAITING && (Sint32)(L->tick - col->due) >= 0) apply_one(L, w, g, slot);
    }
}

void blocklight3_column_loaded(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 found = block3_find(g, cx, cz);
    if (found < 0 || (Uint32)found >= L->cfg.columns || g->cfg.sections != L->cfg.sections) return;
    const Uint32 slot = (Uint32)found;
    BlockLight3Column *col = &bl3_columns(L)[slot];
    if (col->state != BLOCKLIGHT3_ABSENT) {
        if (col->cx == cx && col->cz == cz) return;   /* known already */
        /* The light was not told this slot's last column went: its light is
         * dropped and, to be sure no light it gave stays, all is lit again. */
        bl3_drop_job(w, g, slot);
        if (col->state == BLOCKLIGHT3_LIT) L->columns_lit--;
        else L->columns_waiting--;
        if (col->state == BLOCKLIGHT3_LIT && col->join != BLOCKLIGHT3_JOINED) L->joins_waiting--;
        bl3_column_clear(L, slot);
        bl3_link(L, g, slot, true);
        L->overflowing = 1;
    }
    SDL_zerop(col);
    for (int n = 0; n < 9; n++) col->near[n] = -1;
    col->cx = cx;
    col->cz = cz;
    col->state = BLOCKLIGHT3_WAITING;
    col->due = L->tick + 1u + L->cfg.delay;
    col->edit_seen = block3_column(g, slot)->edit_version;
    col->join = BLOCKLIGHT3_JOINED;
    L->columns_waiting++;
    bl3_link(L, g, slot, false);
    bl3_dispatch(L, w, g, slot);
}
