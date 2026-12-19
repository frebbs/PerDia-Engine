/* =============================================================================
 * physics/block3d_stream.c: the streamer's World side: points, requests, the
 * walk nearest first, the step, the save point
 *
 * THE WALK. Every step visits the columns of every ring nearest first. A
 * SPIRAL, made once at init, lists the offsets (dx, dz) of a disc of radius
 * 2 * BLOCK3_STREAM_RADIUS_MAX sorted by dx^2 + dz^2, then dz, then dx; a
 * point's columns in order are its priority centre plus the spiral's offsets.
 * Several points are walked at once by always taking, of the points' next
 * columns, the one with the least (distance^2, cz, cx): a merge of sorted
 * lists, so the whole walk is in one order that depends on the points alone.
 * A column met twice (two rings overlap) is simply found loaded or requested
 * the second time.
 *
 * WHY IT IS THE SAME ON EVERY RUN. What the step does to the grid and to
 * the state depends on: the points (World state), the tick, the request
 * table (made and emptied only here, by the walk and the loads), the grid
 * (changed only by the loads and unloads decided here and by the game's own
 * edits), and the store's contents (written only by the saves decided here).
 * It never depends on whether a work is finished: a due column whose work
 * is not finished is finished on the spot (block3d_stream_work.c), and a
 * column not due is not loaded even if its work is ready. The works only
 * move time around. (LOOSE mode gives that up for speed: it loads what is
 * ready.)
 *
 * Ownership: init allocates the arrays named in Block3Stream in one go each;
 * free waits for the works and frees them.
 * ============================================================================= */

#include "physics/block3d_stream_internal.h"

#include <SDL3/SDL.h>

/* The spiral's reach: a ring plus how far ahead its centre may sit. */
#define SPIRAL_RADIUS (2 * BLOCK3_STREAM_RADIUS_MAX)

/* Whether offset (dx, dz) is inside the disc of radius r (r^2 + r: a disc
 * a little rounder than the strict one, so radius 1 takes the 3 x 3 square
 * less nothing, and radius 0 the column itself). */
static bool in_disc(Sint64 dx, Sint64 dz, Uint32 r)
{
    return dx * dx + dz * dz <= (Sint64)r * r + r;
}

/* A point's own column (pc) and its priority centre (qc: ahead of it). */
typedef struct Centre {
    Sint32 pcx, pcz, qcx, qcz;
} Centre;

static Centre centre_of(const Block3StreamPoint *p)
{
    Centre c;
    c.pcx = block3_floor16(p->x);
    c.pcz = block3_floor16(p->z);
    const Sint32 lim = (Sint32)(p->radius / 2u);
    const Sint32 ax = block3_floor16((Sint32)SDL_clamp((Sint64)p->x + p->ahead_x, INT32_MIN, INT32_MAX)) - c.pcx;
    const Sint32 az = block3_floor16((Sint32)SDL_clamp((Sint64)p->z + p->ahead_z, INT32_MIN, INT32_MAX)) - c.pcz;
    c.qcx = c.pcx + SDL_clamp(ax, -lim, lim);
    c.qcz = c.pcz + SDL_clamp(az, -lim, lim);
    return c;
}

Uint64 b3s_priority(const Block3Stream *s, Sint32 cx, Sint32 cz)
{
    Uint64 best = UINT64_MAX;
    for (int i = 0; i < BLOCK3_STREAM_POINTS; i++) {
        const Block3StreamPoint *p = &s->state.points[i];
        if (!p->live) continue;
        const Centre c = centre_of(p);
        const Sint64 dx = (Sint64)cx - c.qcx, dz = (Sint64)cz - c.qcz;
        best = SDL_min(best, (Uint64)(dx * dx + dz * dz));
    }
    return best;
}

/* Whether (cx, cz) is inside some point's disc grown by 'extra' ('keep' of
 * that point when keep is true). */
static bool wanted(const Block3Stream *s, Sint32 cx, Sint32 cz, bool keep)
{
    for (int i = 0; i < BLOCK3_STREAM_POINTS; i++) {
        const Block3StreamPoint *p = &s->state.points[i];
        if (!p->live) continue;
        const Centre c = centre_of(p);
        if (in_disc((Sint64)cx - c.pcx, (Sint64)cz - c.pcz, p->radius + (keep ? p->keep : 0u))) return true;
    }
    return false;
}

/* ---- The request table: position -> request, open addressing -------------------- */

static Uint32 home_of(const Block3Stream *s, Sint32 cx, Sint32 cz)
{
    Uint64 h = ((Uint64)(Uint32)cx << 32) ^ (Uint64)(Uint32)cz;
    h = (h ^ (h >> 29)) * 0xBF58476D1CE4E5B9ull;
    return (Uint32)(h >> 32) & (s->table_size - 1u);
}

/* The table place holding (cx, cz), or the empty place where it would go. */
static Uint32 place_of(const Block3Stream *s, Sint32 cx, Sint32 cz)
{
    Uint32 at = home_of(s, cx, cz);
    for (;;) {   /* the table is at least twice the requests: an empty place is always met */
        const Uint32 e = s->request_table[at];
        if (e == 0) return at;
        const Block3StreamRequest *r = &s->requests[e - 1u];
        if (r->cx == cx && r->cz == cz) return at;
        at = (at + 1u) & (s->table_size - 1u);
    }
}

static Block3StreamRequest *request_find(Block3Stream *s, Sint32 cx, Sint32 cz)
{
    const Uint32 e = s->request_table[place_of(s, cx, cz)];
    return e == 0 ? NULL : &s->requests[e - 1u];
}

static Block3StreamRequest *request_add(Block3Stream *s, Sint32 cx, Sint32 cz)
{
    if (s->state.request_count >= s->cfg.requests) return NULL;
    const Uint32 n = s->state.request_count++;
    s->requests[n] = (Block3StreamRequest){ .cx = cx, .cz = cz, .since = s->state.tick };
    s->request_table[place_of(s, cx, cz)] = n + 1u;
    return &s->requests[n];
}

/* Empties table place 'at', shifting later entries of the same run back
 * into it so no search stops early (no tombstones). */
static void table_clear(Block3Stream *s, Uint32 at)
{
    const Uint32 mask = s->table_size - 1u;
    s->request_table[at] = 0;
    for (Uint32 j = (at + 1u) & mask; s->request_table[j] != 0; j = (j + 1u) & mask) {
        const Block3StreamRequest *r = &s->requests[s->request_table[j] - 1u];
        const Uint32 home = home_of(s, r->cx, r->cz);
        /* Entry j may move back to 'at' when its home is not in the run (at, j]. */
        const bool stays = at <= j ? (home > at && home <= j) : (home > at || home <= j);
        if (stays) continue;
        s->request_table[at] = s->request_table[j];
        s->request_table[j] = 0;
        at = j;
    }
}

void b3s_request_remove(Block3Stream *s, Sint32 cx, Sint32 cz)
{
    const Uint32 at = place_of(s, cx, cz);
    const Uint32 e = s->request_table[at];
    if (e == 0) return;
    table_clear(s, at);
    const Uint32 last = --s->state.request_count;
    if (e - 1u != last) {   /* the last request moves into the hole */
        s->requests[e - 1u] = s->requests[last];
        s->request_table[place_of(s, s->requests[last].cx, s->requests[last].cz)] = e;
    }
}

/* ---- Making and freeing -------------------------------------------------------------- */

Block3StreamConfig block3_stream_config(void)
{
    return (Block3StreamConfig){
        .mode = BLOCK3_STREAM_STRICT, .loads_per_tick = 8, .lead = 6, .loose_ms = 2.0f, .works = 32,
        .requests = BLOCK3_STREAM_REQUESTS_MAX, .blob_cap = 128u * 1024u, .saves_per_tick = 4,
    };
}

static Uint32 table_size_for(Uint32 requests)
{
    Uint32 t = 16;
    while (t < 2u * requests) t *= 2u;
    return t;
}

/* Drafts: one for every worker a queue can have and one for the main thread
 * (the last), so a job never indexes past them whatever the queue's size. */
static int drafts_for(const Block3StreamConfig *cfg)
{
    return (cfg->jobs != NULL ? JOBS_WORKERS_MAX : 0) + 1;
}

size_t block3_stream_bytes(const Block3StreamConfig *cfg, const Block3Config *grid)
{
    const size_t big = BLOCK3_BLOB_MAX(grid->sections);
    return (size_t)cfg->requests * sizeof(Block3StreamRequest) + (size_t)table_size_for(cfg->requests) * sizeof(Uint32) +
           2u * (size_t)grid->columns * sizeof(Uint32) + (size_t)(2 * SPIRAL_RADIUS + 1) * (2 * SPIRAL_RADIUS + 1) * 2u * sizeof(Sint16) +
           ((size_t)cfg->works + 1u) * sizeof(Block3StreamWork) + (size_t)cfg->works * cfg->blob_cap + 2u * big +
           (size_t)drafts_for(cfg) * sizeof(Block3Draft);
}

/* Orders spiral offsets: nearer first, then by dz, then dx. */
static int spiral_order(const void *a, const void *b)
{
    const Sint16 *p = a, *q = b;
    const int dp = p[0] * p[0] + p[1] * p[1], dq = q[0] * q[0] + q[1] * q[1];
    if (dp != dq) return dp < dq ? -1 : 1;
    if (p[1] != q[1]) return p[1] < q[1] ? -1 : 1;
    return p[0] < q[0] ? -1 : (p[0] > q[0]);
}

static void make_spiral(Block3Stream *s)
{
    Uint32 n = 0;
    for (int dz = -SPIRAL_RADIUS; dz <= SPIRAL_RADIUS; dz++) {
        for (int dx = -SPIRAL_RADIUS; dx <= SPIRAL_RADIUS; dx++) {
            if (!in_disc(dx, dz, SPIRAL_RADIUS)) continue;
            s->spiral[2u * n] = (Sint16)dx;
            s->spiral[2u * n + 1u] = (Sint16)dz;
            n++;
        }
    }
    SDL_qsort(s->spiral, n, 2 * sizeof *s->spiral, spiral_order);
    s->spiral_count = n;
}

static bool config_ok(const Block3StreamConfig *cfg, const Block3Config *grid)
{
    return cfg->generate != NULL && cfg->works >= 1 && cfg->works <= BLOCK3_STREAM_WORK_MAX && cfg->requests >= 1 &&
           cfg->requests <= BLOCK3_STREAM_REQUESTS_MAX && cfg->blob_cap >= BLOCK3_BLOB_HEADER && grid->columns >= 1 &&
           grid->sections >= 1 && grid->sections <= BLOCK3_MAX_SECTIONS;
}

/* Allocates the arrays; false if any could not be had. */
static bool allocate(Block3Stream *s)
{
    const size_t big = BLOCK3_BLOB_MAX(s->grid.sections);
    s->table_size = table_size_for(s->cfg.requests);
    s->requests = SDL_calloc(s->cfg.requests, sizeof *s->requests);
    s->request_table = SDL_calloc(s->table_size, sizeof *s->request_table);
    s->saved_at = SDL_calloc(s->grid.columns, sizeof *s->saved_at);
    s->save_list = SDL_calloc(s->grid.columns, sizeof *s->save_list);
    s->spiral = SDL_malloc((size_t)(2 * SPIRAL_RADIUS + 1) * (2 * SPIRAL_RADIUS + 1) * 2u * sizeof(Sint16));
    s->works = SDL_calloc(s->cfg.works + 1u, sizeof *s->works);
    s->draft_count = drafts_for(&s->cfg);
    s->drafts = SDL_malloc((size_t)s->draft_count * sizeof *s->drafts);
    s->main_blob = SDL_malloc(big);
    s->save_blob = SDL_malloc(big);
    Uint8 *buffers = SDL_malloc((size_t)s->cfg.works * s->cfg.blob_cap);
    if (s->requests == NULL || s->request_table == NULL || s->saved_at == NULL || s->save_list == NULL || s->spiral == NULL ||
        s->works == NULL || s->drafts == NULL || s->main_blob == NULL || s->save_blob == NULL || buffers == NULL) {
        SDL_free(buffers);
        return false;
    }
    for (Uint32 i = 0; i <= s->cfg.works; i++) {
        Block3StreamWork *w = &s->works[i];
        const bool main = i == s->cfg.works;
        w->buf = main ? s->main_blob : buffers + (size_t)i * s->cfg.blob_cap;   /* work 0 holds the block's start */
        w->cap = main ? big : s->cfg.blob_cap;
        w->generate = s->cfg.generate;
        w->params = s->cfg.params;
        w->seed = s->cfg.seed;
        w->grid = s->grid;
        w->drafts = s->drafts;
        w->delay = s->cfg.job_delay;
    }
    return true;
}

bool block3_stream_init(Block3Stream *s, const Block3StreamConfig *cfg, const Block3Config *grid)
{
    SDL_zerop(s);
    if (!config_ok(cfg, grid)) {
        SDL_Log("block3_stream_init: the config is out of range (a generator, 1..%d works, 1..%d requests)", BLOCK3_STREAM_WORK_MAX,
                BLOCK3_STREAM_REQUESTS_MAX);
        return false;
    }
    s->cfg = *cfg;
    s->grid = *grid;
    if (!allocate(s)) {
        SDL_Log("block3_stream_init: no memory for %zu bytes", block3_stream_bytes(cfg, grid));
        block3_stream_free(s);
        return false;
    }
    make_spiral(s);
    s->made = true;
    return true;
}

void block3_stream_free(Block3Stream *s)
{
    if (s->works != NULL) {
        if (s->made) b3s_works_drain(s);
        if (s->cfg.works > 0) SDL_free(s->works[0].buf);   /* the works' buffers: one block */
    }
    SDL_free(s->requests);
    SDL_free(s->request_table);
    SDL_free(s->saved_at);
    SDL_free(s->save_list);
    SDL_free(s->spiral);
    SDL_free(s->works);
    SDL_free(s->drafts);
    SDL_free(s->main_blob);
    SDL_free(s->save_blob);
    SDL_zerop(s);
}

bool block3_stream_hook(Block3Stream *s, const Block3StreamHooks *hooks)
{
    if (s->hook_count >= BLOCK3_STREAM_HOOKS) return false;
    s->hooks[s->hook_count++] = *hooks;
    return true;
}

void block3_stream_point(Block3Stream *s, int index, const Block3StreamPoint *p)
{
    if (index < 0 || index >= BLOCK3_STREAM_POINTS) return;
    Block3StreamPoint *q = &s->state.points[index];
    if (p == NULL) {
        SDL_zerop(q);
        return;
    }
    *q = *p;
    q->radius = SDL_min(q->radius, (Uint32)BLOCK3_STREAM_RADIUS_MAX);
    q->must = SDL_min(q->must, q->radius);
    q->keep = SDL_min(q->keep, (Uint32)BLOCK3_STREAM_RADIUS_MAX);
    q->live = 1;
}

/* ---- The step ------------------------------------------------------------------------ */

/* Drops requests whose columns left every ring, giving up their works. */
static void drop_unwanted(Block3Stream *s)
{
    for (Uint32 i = s->state.request_count; i-- > 0;) {
        const Block3StreamRequest r = s->requests[i];
        if (wanted(s, r.cx, r.cz, false)) continue;
        Block3StreamWork *w = b3s_work_of(s, r.cx, r.cz);
        if (w != NULL) b3s_work_abandon(s, w);
        b3s_request_remove(s, r.cx, r.cz);
    }
}

/* Unloads, in slot order, the columns outside every ring and its keep. */
static void unload_behind(Block3Stream *s, Block3Grid *g)
{
    for (Uint32 slot = 0; slot < g->cfg.columns; slot++) {
        const Block3Column *c = block3_column(g, slot);
        if (c != NULL && !wanted(s, c->cx, c->cz, true)) (void)b3s_unload(s, g, slot);
    }
}

/* One point's place in the walk. */
typedef struct Cursor {
    Centre c;
    Uint32 at;       /* the next spiral entry */
    Sint64 limit;    /* the walk's reach, squared (r^2 + r) */
} Cursor;

/* What the walk has spent this step. */
typedef struct Walk {
    Uint32 loads;          /* loads beyond 'must' */
    bool   room;           /* false once a load was refused: no more this step but 'must' */
    bool   store_ok;       /* false once the store was busy: no more asks this step */
    Uint32 free_hint;      /* no free work below this one */
    Uint64 load_ns;
} Walk;

/* A free work, or NULL. */
static Block3StreamWork *free_work(Block3Stream *s, Walk *k)
{
    for (; k->free_hint < s->cfg.works; k->free_hint++) {
        if (s->works[k->free_hint].stage == WORK_FREE) return &s->works[k->free_hint];
    }
    return NULL;
}

/* Loads w now, timed. */
static bool load_now(Block3Stream *s, Block3Grid *g, Block3StreamWork *w, Walk *k)
{
    const Uint64 t0 = SDL_GetTicksNS();
    const bool ok = b3s_load(s, g, w);
    k->load_ns += SDL_GetTicksNS() - t0;
    if (!ok) k->room = false;
    return ok;
}

/* One wanted column met by the walk (from point 'p' at centre 'c'). */
static void visit(Block3Stream *s, Block3Grid *g, const Block3StreamPoint *p, const Centre *c, Sint32 cx, Sint32 cz, Walk *k)
{
    if (!in_disc((Sint64)cx - c->pcx, (Sint64)cz - c->pcz, p->radius) || block3_find(g, cx, cz) >= 0) return;
    Block3StreamRequest *r = request_find(s, cx, cz);
    if (r == NULL && (r = request_add(s, cx, cz)) == NULL) {
        s->state.requests_full++;
        return;
    }
    const bool must = in_disc((Sint64)cx - c->pcx, (Sint64)cz - c->pcz, p->must);
    const bool budget = k->room && k->loads < s->cfg.loads_per_tick;
    if (s->cfg.mode == BLOCK3_STREAM_STRICT) {
        if (must || (budget && s->state.tick - r->since >= s->cfg.lead)) {
            if (load_now(s, g, b3s_work_finish(s, cx, cz), k) && !must) k->loads++;
            return;
        }
    } else {
        Block3StreamWork *w = b3s_work_of(s, cx, cz);
        if (w != NULL && w->stage == WORK_READY && budget && (double)k->load_ns < (double)s->cfg.loose_ms * 1e6) {
            if (load_now(s, g, w, k)) k->loads++;
            return;
        }
    }
    if (!k->store_ok || b3s_work_of(s, cx, cz) != NULL) return;
    Block3StreamWork *w = free_work(s, k);
    if (w != NULL && !b3s_work_start(s, w, cx, cz)) k->store_ok = false;
}

/* Walks every ring nearest first (the merge described at the top). */
static void walk(Block3Stream *s, Block3Grid *g, Walk *k)
{
    Cursor cur[BLOCK3_STREAM_POINTS];
    for (int i = 0; i < BLOCK3_STREAM_POINTS; i++) {
        const Block3StreamPoint *p = &s->state.points[i];
        cur[i].c = centre_of(p);
        const Sint64 reach = (Sint64)p->radius + SDL_abs(cur[i].c.qcx - cur[i].c.pcx) + SDL_abs(cur[i].c.qcz - cur[i].c.pcz);
        cur[i].limit = p->live ? reach * reach + reach : -1;
        cur[i].at = 0;
    }
    for (;;) {
        int best = -1;
        Sint64 bd = 0;
        Sint32 bx = 0, bz = 0;
        for (int i = 0; i < BLOCK3_STREAM_POINTS; i++) {
            if (cur[i].at >= s->spiral_count) continue;
            const Sint16 *o = &s->spiral[2u * cur[i].at];
            const Sint64 d = (Sint64)o[0] * o[0] + (Sint64)o[1] * o[1];
            if (d > cur[i].limit) continue;
            const Sint32 x = cur[i].c.qcx + o[0], z = cur[i].c.qcz + o[1];
            if (best < 0 || d < bd || (d == bd && (z < bz || (z == bz && x < bx)))) {
                best = i;
                bd = d;
                bx = x;
                bz = z;
            }
        }
        if (best < 0) return;
        cur[best].at++;
        visit(s, g, &s->state.points[best], &cur[best].c, bx, bz, k);
    }
}

/* Writes a few columns of the save point. */
static void save_some(Block3Stream *s, Block3Grid *g)
{
    for (Uint32 n = 0; n < s->cfg.saves_per_tick && s->state.save_left > 0; n++) {
        const Uint32 slot = s->save_list[--s->state.save_left];
        if (block3_stream_dirty(s, g, slot)) b3s_save_slot(s, g, slot);
    }
}

/* Settled: every live point's ring loaded and no request. Calls the hook on the change. */
static void check_settled(Block3Stream *s, Block3Grid *g)
{
    bool now = s->state.request_count == 0;
    for (int i = 0; now && i < BLOCK3_STREAM_POINTS; i++) {
        const Block3StreamPoint *p = &s->state.points[i];
        if (p->live) now = block3_stream_ready(g, p->x, p->z, p->radius);
    }
    if (now && !s->state.settled) {
        for (Uint32 h = 0; h < s->hook_count; h++) {
            if (s->hooks[h].settled != NULL) s->hooks[h].settled(s->hooks[h].user, g);
        }
    }
    s->state.settled = now ? 1u : 0u;
}

void block3_stream_step(Block3Stream *s, Block3Grid *g)
{
    if (!s->made || g->magic != BLOCK3_MAGIC) return;
    const Uint64 t0 = SDL_GetTicksNS();
    b3s_collect(s);
    save_some(s, g);
    unload_behind(s, g);
    drop_unwanted(s);
    Walk k = { .room = true, .store_ok = true };
    walk(s, g, &k);
    check_settled(s, g);
    s->state.tick++;
    Block3StreamMachinery *m = &s->machinery;
    m->load_ns = k.load_ns;
    m->worst_load_ns = SDL_max(m->worst_load_ns, k.load_ns);
    m->step_ns = SDL_GetTicksNS() - t0;
    m->worst_step_ns = SDL_max(m->worst_step_ns, m->step_ns);
    m->works_busy = m->works_ready = 0;
    for (Uint32 i = 0; i < s->cfg.works; i++) {
        m->works_busy += s->works[i].stage != WORK_FREE && s->works[i].stage != WORK_READY;
        m->works_ready += s->works[i].stage == WORK_READY;
    }
}

/* ---- Questions and the save point ----------------------------------------------------- */

bool block3_stream_ready(const Block3Grid *g, Sint32 x, Sint32 z, Uint32 radius)
{
    const Sint32 cx = block3_floor16(x), cz = block3_floor16(z), r = (Sint32)SDL_min(radius, (Uint32)BLOCK3_STREAM_RADIUS_MAX);
    for (Sint32 dz = -r; dz <= r; dz++) {
        for (Sint32 dx = -r; dx <= r; dx++) {
            if (in_disc(dx, dz, (Uint32)r) && block3_find(g, cx + dx, cz + dz) < 0) return false;
        }
    }
    return true;
}

Block3StreamColumn block3_stream_column(const Block3Stream *s, const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 slot = block3_find(g, cx, cz);
    if (slot >= 0) {
        if (block3_stream_dirty(s, g, (Uint32)slot)) return BLOCK3_STREAM_EDITED;
        return wanted(s, cx, cz, false) ? BLOCK3_STREAM_LOADED : BLOCK3_STREAM_KEPT;
    }
    for (Uint32 i = 0; s->made && i <= s->cfg.works; i++) {
        const Block3StreamWork *w = &s->works[i];
        if (w->stage == WORK_FREE || w->abandoned || w->cx != cx || w->cz != cz) continue;
        return w->stage == WORK_READY ? BLOCK3_STREAM_READY : BLOCK3_STREAM_WORKING;
    }
    if (s->made && s->request_table[place_of(s, cx, cz)] != 0) return BLOCK3_STREAM_WANTED;
    return BLOCK3_STREAM_NONE;
}

bool block3_stream_dirty(const Block3Stream *s, const Block3Grid *g, Uint32 slot)
{
    const Block3Column *c = block3_column(g, slot);
    return c != NULL && s->made && slot < s->grid.columns && (c->flags & BLOCK3_EDITED) != 0 && c->edit_version >= s->saved_at[slot];
}

void block3_stream_save_begin(Block3Stream *s, Block3Grid *g)
{
    if (!s->made) return;
    Uint32 n = 0;
    for (Uint32 slot = g->cfg.columns; slot-- > 0;) {   /* listed from the top: written from the bottom slot up */
        if (block3_stream_dirty(s, g, slot)) s->save_list[n++] = slot;
    }
    s->state.save_left = n;
}

bool block3_stream_save_done(const Block3Stream *s)
{
    return s->state.save_left == 0;
}

bool block3_stream_save_all(Block3Stream *s, Block3Grid *g)
{
    if (!s->made) return false;
    s->state.save_left = 0;
    for (Uint32 slot = 0; slot < g->cfg.columns; slot++) {
        if (block3_stream_dirty(s, g, slot)) b3s_save_slot(s, g, slot);
    }
    const Block3Store *st = s->cfg.store;
    return st == NULL || st->flush(st->self);
}

void block3_stream_reset_worst(Block3Stream *s)
{
    s->machinery.worst_step_ns = s->machinery.worst_load_ns = 0;
}
