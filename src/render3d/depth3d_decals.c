/* =============================================================================
 * render3d/depth3d_decals.c: decals' calls, ready-made decals and the POOL
 * (see depth3d_decals.h)
 *
 * The frame, on the CPU:
 *   - depth3_decals_clock and depth3_decal only write down what they are
 *     given (the clock; each decal with its tick, up to DEPTH3_DECALS_GIVEN);
 *   - depth3_decals_advance (from depth3_end, on every pass: a collecting one
 *     too) takes the ticks since the last clock's, keeps the given decals
 *     whose ticks are among them, puts those in order of tick (a stable
 *     sort: the order given within one tick), and lays them into the RING
 *     one after another. Each new one past the pool's limit lets the oldest
 *     go first (counted as 'replaced' if its life was not over).
 * So the pool after a run of ticks is the same however the ticks fell into
 * frames (the test checks it). What is in view, and the GPU's rows, are
 * depth3d_decals_bin.c's.
 * ============================================================================= */
#include "render3d/depth3d_decals_internal.h"
#include "render3d/depth3d_surface.h"   /* DEPTH3_MAX_SURFACES: a picture's number */
#include "core/config.h"   /* GAME_TICK_DT: the fixed tick */

/* The pass's pool, made zeroed on first use (about 0.7 MB, most of it the ring). NULL if memory ran out. */
static struct Depth3DecalPass *ensure_pass(Depth3 *d)
{
    if (d->decals == NULL) {
        d->decals = SDL_calloc(1, sizeof *d->decals);   /* sizeof *ptr: the struct's size, its arrays too */
        if (d->decals != NULL) d->decals->limit = DEPTH3_DECALS_MAX;
    }
    return d->decals;
}

void depth3_decals_shutdown(Depth3 *d)
{
    SDL_free(d->decals);   /* SDL_free(NULL) does nothing */
    d->decals = NULL;
}

/* ---- The frame's calls ------------------------------------------------------- */

void depth3_decals_begin_frame(Depth3 *d)
{
    struct Depth3DecalPass *p = d->decals;
    if (p == NULL) return;   /* no decal yet: nothing to clear */
    p->given_count = 0;
    p->clocked = false;
    p->shown = 0;
    p->written = false;
    p->stats.dropped = 0;
}

void depth3_decals_clock(Depth3 *d, Uint64 tick, float alpha)
{
    if (!d->in_frame) return;
    struct Depth3DecalPass *p = ensure_pass(d);
    if (p == NULL) return;
    p->clocked = true;
    p->now = tick;
    p->alpha = SDL_clamp(alpha, 0.0f, 1.0f);
}

bool depth3_decal(Depth3 *d, const Depth3Decal *decal, Uint64 tick)
{
    if (!d->in_frame) {
        if (d->decals != NULL) d->decals->stats.dropped++;   /* outside a frame: counted only once there is a pool */
        return false;
    }
    struct Depth3DecalPass *p = ensure_pass(d);
    if (p == NULL) return false;
    if (!(decal->width > 0.0f) || !(decal->height > 0.0f) || !(decal->color.a > 0.0f) ||
        p->given_count >= DEPTH3_DECALS_GIVEN) {   /* !(x > 0): a NaN is refused too */
        p->stats.dropped++;
        return false;
    }
    Depth3DecalSlot *s = &p->given[p->given_count++];
    s->decal = *decal;   /* a copy: the caller's may go */
    s->tick = tick;
    if (!(s->decal.depth > 0.0f)) s->decal.depth = SDL_min(decal->width, decal->height) / 3.0f;
    if (!(s->decal.angle > 0.0f)) s->decal.angle = DEPTH3_DECAL_ANGLE;
    return true;
}

void depth3_decals_limit(Depth3 *d, int max)
{
    struct Depth3DecalPass *p = ensure_pass(d);
    if (p != NULL) p->limit = max >= 1 && max <= DEPTH3_DECALS_MAX ? max : DEPTH3_DECALS_MAX;
}

/* Every decal forgotten; the counts since the start begin again. */
static void clear_pass(struct Depth3DecalPass *p)
{
    p->low = p->made;
    p->started = false;
    p->stats.total = 0;
    p->stats.replaced = 0;
}

void depth3_decals_clear(Depth3 *d)
{
    if (d->decals != NULL) clear_pass(d->decals);
}

Depth3DecalStats depth3_decals_stats(const Depth3 *d)
{
    Depth3DecalStats none;
    SDL_zero(none);
    return d != NULL && d->decals != NULL ? d->decals->stats : none;
}

/* ---- The pool ------------------------------------------------------------------ */

/* A decal's age (depth3d_decals_internal.h): the ticks since its own, and the frame's way into the next. */
float depth3_decals_age(const struct Depth3DecalPass *p, Uint64 tick)
{
    const double ticks = (double)(p->now - tick) + (double)p->alpha;   /* tick <= now: made only up to the clock */
    return (float)(ticks * (double)GAME_TICK_DT);
}

/* Is decal number 'seq' (in its ring slot) still alive at the frame's clock? */
static bool alive(const struct Depth3DecalPass *p, Uint64 seq)
{
    const Depth3DecalSlot *s = &p->ring[seq % DEPTH3_DECALS_MAX];
    return dc3_life(depth3_decals_age(p, s->tick), s->decal.life, s->decal.fade) > 0.0f;
}

/* The oldest let go until no more than 'keep' are left (counted if still alive). */
static void let_go(struct Depth3DecalPass *p, Uint64 keep)
{
    while (p->made - p->low > keep) {
        if (alive(p, p->low)) p->stats.replaced++;
        p->low++;
    }
}

/* 'given' (the frame's, 'count' of them) in order of tick, the order given
 * kept among equal ticks: an insertion sort (stable; at most DEPTH3_DECALS_GIVEN). */
static void sort_by_tick(Depth3DecalSlot *given, int count)
{
    for (int i = 1; i < count; i++) {
        const Depth3DecalSlot s = given[i];   /* a copy: its place is written over below */
        int j = i;
        while (j > 0 && given[j - 1].tick > s.tick) {
            given[j] = given[j - 1];
            j--;
        }
        given[j] = s;
    }
}

/* Keeps the given decals whose ticks this frame makes: from 'next' to the
 * clock's tick. The first clock (or one that went back, after a clear)
 * makes its own tick's only. */
static int keep_this_frame(struct Depth3DecalPass *p)
{
    if (!p->started || p->now + 1u < p->next) {
        if (p->started) clear_pass(p);
        p->started = true;
        p->next = p->now;
    }
    int kept = 0;
    for (int i = 0; i < p->given_count; i++) {
        if (p->given[i].tick >= p->next && p->given[i].tick <= p->now) p->given[kept++] = p->given[i];
    }
    p->next = p->now + 1u;
    return kept;
}

void depth3_decals_advance(Depth3 *d)
{
    struct Depth3DecalPass *p = d->decals;
    if (p == NULL) return;
    p->stats.made = 0;
    p->stats.limit = (Uint32)p->limit;
    p->stats.shown = p->stats.unshown = p->stats.cell_full = 0;   /* depth3_decals_bin's, with a GPU */
    if (!p->clocked) return;   /* no clock: nothing made, nothing shown (the pool waits) */
    const int count = keep_this_frame(p);
    sort_by_tick(p->given, count);
    for (int i = 0; i < count; i++) {
        let_go(p, (Uint64)p->limit - 1u);   /* room for one more: the oldest goes first */
        p->ring[p->made % DEPTH3_DECALS_MAX] = p->given[i];
        p->made++;
    }
    let_go(p, (Uint64)p->limit);   /* a limit lowered since the last frame */
    p->stats.made = (Uint32)count;
    p->stats.total += (Uint64)count;
    Uint32 live = 0;
    for (Uint64 seq = p->low; seq < p->made; seq++) live += alive(p, seq) ? 1u : 0u;
    p->stats.alive = live;
    p->given_count = 0;
}

/* ---- A decal's box and rows --------------------------------------------------- */

Depth3DecalBox depth3_decal_box(const Depth3Decal *decal, float scale)
{
    Depth3DecalBox b;
    b.at = decal->at;
    b.n = vec3_normalise(decal->normal, vec3(0.0f, 1.0f, 0.0f));
    /* The picture's up: the world's up seen on a wall; +z on a floor or a ceiling. */
    const Vec3 up = SDL_fabsf(b.n.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(0.0f, 0.0f, 1.0f);
    const Vec3 v0 = vec3_normalise(vec3_sub(up, vec3_scale(b.n, vec3_dot(up, b.n))), vec3(0.0f, 0.0f, 1.0f));
    const Vec3 u0 = vec3_cross(v0, b.n);   /* u = v x n: across, to the right as the face is seen from outside */
    const float c = SDL_cosf(decal->turn), s = SDL_sinf(decal->turn);
    b.u = vec3_add(vec3_scale(u0, c), vec3_scale(v0, s));
    b.v = vec3_sub(vec3_scale(v0, c), vec3_scale(u0, s));
    const float k = SDL_max(scale, 1e-3f);
    b.half_u = SDL_max(decal->width, 1e-4f) * 0.5f * k;
    b.half_v = SDL_max(decal->height, 1e-4f) * 0.5f * k;
    b.half_n = SDL_max(decal->depth, 1e-4f);
    return b;
}

float depth3_decal_reach(const Depth3DecalBox *box)
{
    return SDL_sqrtf(box->half_u * box->half_u + box->half_v * box->half_v + box->half_n * box->half_n);
}

/* One row: 'axis' / 'half', and the part that takes the centre off. */
static void box_row(Vec3 axis, float half, Vec3 at, float *out)
{
    const float k = 1.0f / half;
    out[0] = axis.x * k;
    out[1] = axis.y * k;
    out[2] = axis.z * k;
    out[3] = -vec3_dot(axis, at) * k;
}

void depth3_decals_record(const Depth3Decal *decal, float scale, float strength, float *out)
{
    const Depth3DecalBox b = depth3_decal_box(decal, scale);
    box_row(b.u, b.half_u, b.at, out);
    box_row(b.v, b.half_v, b.at, out + 4);
    box_row(b.n, b.half_n, b.at, out + 8);
    out[12] = decal->color.r;
    out[13] = decal->color.g;
    out[14] = decal->color.b;
    out[15] = SDL_clamp(strength, 0.0f, 1.0f);
    out[16] = (float)SDL_clamp(decal->profile, 0, DEPTH3_DECAL_PROFILES - 1);
    out[17] = decal->param;
    out[18] = decal->blend == DEPTH3_DECAL_MULTIPLY ? 1.0f : 0.0f;
    out[19] = (float)(decal->seed & 0xFFFFFFu);   /* 24 bits: a float holds them exactly */
    out[20] = decal->shine > 0.0f ? SDL_min(decal->shine, 1.0f) : (decal->shine < 0.0f ? -1.0f : 0.0f);
    out[21] = SDL_clamp(decal->gloss, 0.0f, 1.0f);
    out[22] = SDL_max(decal->glow, 0.0f);
    out[23] = decal->picture >= 1 && decal->picture <= DEPTH3_MAX_SURFACES ? (float)(decal->picture - 1) : -1.0f;
    out[24] = b.n.x;
    out[25] = b.n.y;
    out[26] = b.n.z;
    out[27] = SDL_clamp(decal->angle > 0.0f ? decal->angle : DEPTH3_DECAL_ANGLE, 0.01f, 0.95f);
}

/* ---- Ready-made --------------------------------------------------------------- */

Depth3Decal depth3_decal_preset(Depth3DecalPreset preset, Vec3 at, Vec3 normal, float size, Uint32 seed)
{
    Depth3Decal k;
    SDL_zero(k);   /* a preset not in the list: no width, which makes nothing */
    const float s = size > 0.0f ? size : 0.5f;
    const float turn = dc3_unit(dc3_hash(seed, 7u)) * 6.2831853f;   /* each seed its own turn */
    switch (preset) {
    case DEPTH3_DECALS_BLOOD:
        k = (Depth3Decal){ .profile = DEPTH3_DECAL_SPLAT, .color = { 0.42f, 0.025f, 0.02f, 0.95f },
                           .shine = 0.12f, .gloss = 0.6f };
        break;
    case DEPTH3_DECALS_POOL:
        k = (Depth3Decal){ .profile = DEPTH3_DECAL_POOL, .color = { 0.34f, 0.015f, 0.012f, 0.97f },
                           .shine = 0.22f, .gloss = 0.85f, .grow = 3.0f };
        break;
    case DEPTH3_DECALS_SCORCH:
        k = (Depth3Decal){ .profile = DEPTH3_DECAL_SCORCH, .blend = DEPTH3_DECAL_MULTIPLY,
                           .color = { 0.14f, 0.12f, 0.1f, 1.0f }, .shine = -1.0f };
        break;
    case DEPTH3_DECALS_BULLET:
        k = (Depth3Decal){ .profile = DEPTH3_DECAL_HOLE, .color = { 0.32f, 0.31f, 0.29f, 1.0f }, .shine = -1.0f };
        break;
    case DEPTH3_DECALS_RUNE:
        k = (Depth3Decal){ .profile = DEPTH3_DECAL_GLYPH, .param = 2.0f, .color = { 0.25f, 0.8f, 1.0f, 1.0f },
                           .glow = 4.0f, .life = 8.0f, .fade = 2.0f };
        break;
    default:
        return k;
    }
    k.at = at;
    k.normal = normal;
    k.turn = preset == DEPTH3_DECALS_RUNE ? 0.0f : turn;   /* a sign reads upright */
    k.width = k.height = s;
    k.seed = seed;
    return k;
}

void depth3_decal_blood(Depth3 *d, Vec3 at, Vec3 normal, float size, Uint32 seed, Uint64 tick)
{
    const Depth3Decal k = depth3_decal_preset(DEPTH3_DECALS_BLOOD, at, normal, size, seed);
    (void)depth3_decal(d, &k, tick);
}

void depth3_decal_scorch(Depth3 *d, Vec3 at, Vec3 normal, float size, Uint32 seed, Uint64 tick)
{
    const Depth3Decal k = depth3_decal_preset(DEPTH3_DECALS_SCORCH, at, normal, size, seed);
    (void)depth3_decal(d, &k, tick);
}

void depth3_decal_bullet(Depth3 *d, Vec3 at, Vec3 normal, float size, Uint32 seed, Uint64 tick)
{
    const Depth3Decal k = depth3_decal_preset(DEPTH3_DECALS_BULLET, at, normal, size, seed);
    (void)depth3_decal(d, &k, tick);
}

/* ---- The uniforms ------------------------------------------------------------- */

void depth3_decals_uniforms(const Depth3 *d, Depth3FragmentUniforms *u)
{
    const struct Depth3DecalPass *p = d->decals;
    const bool on = p != NULL && p->written && p->shown > 0;   /* written: not a frame whose upload failed */
    u->ambient[3] = on ? (float)p->shown : 0.0f;          /* 0: the shaders read no decal */
    u->sky_up[3] = on ? (float)p->row_base : 0.0f;        /* their first row in 'lamp' */
    u->sun_dir[3] = on ? (float)p->table_base : 0.0f;     /* their table's first word in 'cluster' */
}
