/* =============================================================================
 * render3d/depth3d_particles.c: the particles' CPU side (see depth3d_particles.h)
 *
 * The emitters a frame is given, the kinds' slots, the frame's PLAN and the
 * RING's bookkeeping; no GPU here (depth3d_particles_gpu.c), so all of it
 * runs on a collecting pass and the tests check it headless.
 *
 * THE PLAN (depth3_particles_advance). The ticks stepped this frame are the
 * ones from 'next' (the first not stepped yet) to the clock's tick. For each
 * of those ticks in turn, and for each call in the order given, a burst of
 * that tick or a stream (its count for that tick) becomes one EMISSION,
 * laid after the one before it at the ring's head. Nothing in that depends
 * on how the ticks fall into frames: three frames of a tick each and one
 * frame of three ticks make the same emissions with the same numbers (as
 * long as the game gives the same calls in both).
 *
 * THE RING. Every particle made gets the next number (Uint64: it never
 * wraps), its slot that number modulo DEPTH3_PARTICLES_MAX. Each frame's
 * births are remembered with the tick after which they are all dead (from
 * the longest life of the kinds born); the first remembered births not dead
 * yet start the LIVE STRETCH, which ends at the newest. Only that stretch is
 * stepped and drawn. When it would be longer than the ring, its oldest are
 * written over early ('cut').
 *
 * A KIND'S SLOT. A call's kind is packed into the rows the shader reads;
 * equal rows share a slot. A slot is free again once the last particle born
 * of it must be dead (kind_until), so a kind that changes every frame (a
 * colour that pulses) uses a slot a frame for its particles' lives: give a
 * changing colour as the emit's TINT instead, which every particle keeps.
 * ============================================================================= */
#include "render3d/depth3d_particles.h"
#include "render3d/depth3d_particles_internal.h"
#include "render3d/depth3d_blend_internal.h"   /* DEPTH3_BLEND_FLAG_...: what the quads' shader reads */

#include "core/config.h"   /* GAME_TICK_DT: the fixed tick the particles step by */

/* ---- Small helpers ------------------------------------------------------------ */

static void set4(float out[4], float a, float b, float c, float e)
{
    out[0] = a; out[1] = b; out[2] = c; out[3] = e;
}

/* A float's bits as an integer (for the hash and for the shader's list). */
static Uint32 bits_of(float f)
{
    Uint32 u;
    SDL_memcpy(&u, &f, sizeof u);   /* sizeof u: 4 bytes, the same as a float's */
    return u;
}

static float float_of(Uint32 u)
{
    float f;
    SDL_memcpy(&f, &u, sizeof f);
    return f;
}

/* The ticks a life of 'seconds' lasts, rounded up, plus one for the tick it is born in. */
static Uint64 life_ticks(float seconds)
{
    return (Uint64)SDL_ceilf(SDL_clamp(seconds, 0.0f, DEPTH3_PARTICLES_MAX_LIFE) / GAME_TICK_DT) + 1u;
}

/* The pass's struct, allocated (zeroed) the first time. NULL if the memory could not be had. */
static struct Depth3ParticlePass *ensure_pass(Depth3 *d)
{
    if (d->particles == NULL) d->particles = SDL_calloc(1, sizeof *d->particles);   /* sizeof *ptr: the struct's size */
    return d->particles;
}

/* ---- Kinds and emits ---------------------------------------------------------- */

/* A kind as the shader's eight rows (engine_particles3d.comp), the numbers kept in their ranges. */
static void pack_kind(const Depth3ParticleKind *k, float rows[DEPTH3_PARTICLES_KIND_ROWS][4])
{
    const float life_max = SDL_clamp(k->life_max, 0.0f, DEPTH3_PARTICLES_MAX_LIFE);
    const float life_min = SDL_clamp(k->life_min, 0.0f, life_max);
    float flags = DEPTH3_BLEND_FLAG_NEAR_FADE;   /* every particle faces the eye: it thins as the eye nears */
    if (k->mode == DEPTH3_BLEND_ADD) flags += DEPTH3_BLEND_FLAG_ADD;
    else if (k->lamps) flags += DEPTH3_BLEND_FLAG_LAMPS;
    const int hit = SDL_clamp(k->hit, (int)DEPTH3_PARTICLE_PASS, (int)DEPTH3_PARTICLE_DIE);
    set4(rows[0], k->gravity.x, k->gravity.y, k->gravity.z, SDL_max(k->drag, 0.0f));
    set4(rows[1], k->wind.x, k->wind.y, k->wind.z, SDL_clamp(k->bounce, 0.0f, 1.0f));
    set4(rows[2], SDL_clamp(k->friction, 0.0f, 1.0f), (float)hit, life_min, life_max);
    set4(rows[3], SDL_max(k->size_start, 0.0f), SDL_max(k->size_end, 0.0f), SDL_max(k->stretch, 0.0f), k->spin);
    set4(rows[4], k->color_start.r, k->color_start.g, k->color_start.b, k->color_start.a);
    set4(rows[5], k->color_end.r, k->color_end.g, k->color_end.b, k->color_end.a);
    set4(rows[6], (float)k->profile, flags, k->param, k->glow);
    set4(rows[7], SDL_max(k->soft, 0.0f), SDL_clamp(k->fade_in, 0.0f, 1.0f), 0.0f, 0.0f);
}

/* An emit with its defaults put in: a way of length 1 (up for none), a tint, a size, speeds in order. */
static Depth3ParticleEmit fill_emit(const Depth3ParticleEmit *e)
{
    Depth3ParticleEmit out = *e;   /* a copy: the caller's stays as given */
    out.direction = vec3_normalise(e->direction, vec3(0.0f, 1.0f, 0.0f));
    if (e->tint.r == 0.0f && e->tint.g == 0.0f && e->tint.b == 0.0f && e->tint.a == 0.0f) out.tint = (Color){ 1, 1, 1, 1 };
    if (!(e->size > 0.0f)) out.size = 1.0f;
    out.radius = SDL_max(e->radius, 0.0f);
    out.spread = SDL_clamp(e->spread, 0.0f, SDL_PI_F);
    out.speed_min = SDL_max(e->speed_min, 0.0f);
    out.speed_max = SDL_max(e->speed_max, out.speed_min);
    return out;
}

bool depth3_particles_add(struct Depth3ParticlePass *p, const Depth3ParticleKind *kind, const Depth3ParticleEmit *emit,
                         bool stream, float rate, Uint32 count, Uint64 tick)
{
    if (kind->mode == DEPTH3_BLEND_NONE || !(kind->life_max > 0.0f) || (stream ? !(rate > 0.0f) : count == 0)) return true;
    if (p->call_count >= DEPTH3_PARTICLES_MAX_EMITTERS) {
        p->refused++;
        return false;
    }
    Depth3ParticleCall *c = &p->calls[p->call_count++];
    pack_kind(kind, c->kind);
    c->life_max = c->kind[2][3];
    c->emit = fill_emit(emit);
    c->stream = stream;
    c->rate = rate;
    c->count = SDL_min(count, (Uint32)DEPTH3_PARTICLES_MAX);
    c->tick = tick;
    return true;
}

/* One call added to the frame's list: in a frame only. */
static bool add_call(Depth3 *d, const Depth3ParticleKind *kind, const Depth3ParticleEmit *emit, bool stream, float rate,
                     Uint32 count, Uint64 tick)
{
    if (!d->in_frame) {
        if (d->particles != NULL) d->particles->refused++;   /* outside a frame: counted only once there is a pass */
        return false;
    }
    struct Depth3ParticlePass *p = ensure_pass(d);
    return p != NULL && depth3_particles_add(p, kind, emit, stream, rate, count, tick);
}

/* ---- The frame ---------------------------------------------------------------- */

void depth3_particles_begin_frame(Depth3 *d)
{
    struct Depth3ParticlePass *p = d->particles;
    if (p == NULL) return;   /* no emitter yet: nothing to clear */
    p->call_count = 0;
    p->clocked = false;
    p->refused = 0;
    p->ready = false;
}

void depth3_particles_clock(Depth3 *d, Uint64 tick, float alpha)
{
    /* The CPU side is made here (a game that clocks means to emit: a burst given in this very frame needs
     * the clock); the GPU objects only by the first frame with a particle in flight. */
    if (!d->in_frame) return;
    struct Depth3ParticlePass *p = ensure_pass(d);
    if (p == NULL) return;
    p->clocked = true;
    p->now = tick;
    p->alpha = SDL_clamp(alpha, 0.0f, 1.0f);
}

bool depth3_particles_burst(Depth3 *d, const Depth3ParticleKind *kind, const Depth3ParticleEmit *emit, Uint32 count,
                            Uint64 tick)
{
    return add_call(d, kind, emit, false, 0.0f, count, tick);
}

bool depth3_particles_stream(Depth3 *d, const Depth3ParticleKind *kind, const Depth3ParticleEmit *emit, float rate)
{
    return add_call(d, kind, emit, true, rate, 0, 0);
}

/* The ring emptied, the kinds forgotten; 'next' and the counts since the start begin again. */
static void clear_pass(struct Depth3ParticlePass *p)
{
    p->live_first = p->total;
    p->birth_head = p->birth_count = 0;
    p->emitted = p->cut = 0;
    p->started = false;
    SDL_memset(p->kind_set, 0, sizeof p->kind_set);
    SDL_memset(p->kind_until, 0, sizeof p->kind_until);
}

void depth3_particles_clear(Depth3 *d)
{
    if (d->particles != NULL) clear_pass(d->particles);
}

Depth3ParticleStats depth3_particles_stats(const Depth3 *d)
{
    Depth3ParticleStats s;
    SDL_zero(s);
    const struct Depth3ParticlePass *p = d->particles;
    if (p == NULL) return s;
    s.in_flight = p->in_flight;
    s.born = p->born;
    s.steps = p->steps;
    for (int i = 0; i < DEPTH3_PARTICLES_KINDS; i++) {
        if (p->kind_set[i] && p->kind_until[i] >= p->next) s.kinds++;
    }
    s.dropped = p->dropped;
    s.emitted = p->emitted;
    s.cut = p->cut;
    return s;
}

/* ---- The plan ------------------------------------------------------------------ */

/* The slot of a call's kind: the slot with the same rows, or a free one
 * (never set, or its last particle dead before 'from'). -1: none free. */
static int kind_slot(struct Depth3ParticlePass *p, const Depth3ParticleCall *c, Uint64 from)
{
    int free_slot = -1;
    for (int i = 0; i < DEPTH3_PARTICLES_KINDS; i++) {
        if (p->kind_set[i] && SDL_memcmp(p->kinds[i], c->kind, sizeof c->kind) == 0) return i;
        if (free_slot < 0 && (!p->kind_set[i] || p->kind_until[i] < from)) free_slot = i;
    }
    if (free_slot >= 0) {
        SDL_memcpy(p->kinds[free_slot], c->kind, sizeof c->kind);
        p->kind_set[free_slot] = true;
        p->kind_until[free_slot] = from;   /* taken: not free again within this frame */
    }
    return free_slot;
}

/* An emission's seed: the emit's, its tick and its place, hashed together
 * (so two at one tick in two places differ, and nothing depends on the frame). */
static Uint32 emission_seed(const Depth3ParticleEmit *e, Uint64 tick)
{
    Uint32 s = depth3_particles_hash(e->seed, (Uint32)tick);
    s = depth3_particles_hash(s, (Uint32)(tick >> 32));
    s = depth3_particles_hash(s, bits_of(e->at.x));
    s = depth3_particles_hash(s, bits_of(e->at.y));
    return depth3_particles_hash(s, bits_of(e->at.z));
}

/* One emission at the plan's end; false (counted) when the plan is full. */
static bool add_emission(struct Depth3ParticlePass *p, const Depth3ParticleCall *c, Uint32 kind, Uint32 count, Uint32 step,
                         Uint64 tick, Uint32 first)
{
    if (p->plan_count >= DEPTH3_PARTICLES_MAX_EMISSIONS) {
        p->dropped++;
        return false;
    }
    Depth3ParticleEmission *e = &p->plan[p->plan_count++];
    const Depth3ParticleEmit *m = &c->emit;
    set4(e->at, m->at.x, m->at.y, m->at.z, m->radius);
    set4(e->dir, m->direction.x, m->direction.y, m->direction.z, m->spread);
    set4(e->speed, m->speed_min, m->speed_max, m->size, 0.0f);
    set4(e->base, m->velocity.x, m->velocity.y, m->velocity.z, 0.0f);
    set4(e->tint, m->tint.r, m->tint.g, m->tint.b, m->tint.a);
    e->first = first;
    e->count = count;
    e->kind = kind;
    e->step = step;
    e->seed = emission_seed(m, tick);
    e->index_base = 0;
    return true;
}

/* The ticks to step this frame, 'next' moved past them; a clock that went back clears the pool. */
static Uint32 frame_steps(struct Depth3ParticlePass *p)
{
    if (!p->started || p->now + 1u < p->next) {   /* the first clock, or one before the last: a new run */
        if (p->started) clear_pass(p);
        p->started = true;
        p->next = p->now;
    }
    if (p->now + 1u - p->next > DEPTH3_PARTICLES_MAX_STEPS) {
        /* A gap past the most: the ticks before the last few are not stepped, so the particles in flight
         * PAUSE through them; their deaths and their kinds' ends move on by as much, or the ring would
         * forget particles still alive on the GPU and give their kinds' slots away. */
        const Uint64 skipped = p->now + 1u - DEPTH3_PARTICLES_MAX_STEPS - p->next;
        for (Uint32 i = 0; i < p->birth_count; i++) p->births[(p->birth_head + i) % DEPTH3_PARTICLES_HISTORY].dead += skipped;
        for (int i = 0; i < DEPTH3_PARTICLES_KINDS; i++) {
            if (p->kind_set[i] && p->kind_until[i] >= p->next) p->kind_until[i] += skipped;
        }
        p->next += skipped;
    }
    return (Uint32)(p->now + 1u - p->next);   /* 0 when this frame is in the same tick as the last */
}

/* The new particles past the ring's room: the plan's oldest left out (their count in 'cut'). */
static Uint32 trim_plan(struct Depth3ParticlePass *p, Uint32 made)
{
    Uint32 over = made > (Uint32)DEPTH3_PARTICLES_MAX ? made - (Uint32)DEPTH3_PARTICLES_MAX : 0u;
    p->cut += over;
    Uint32 kept = 0, first = 0;
    for (Uint32 i = 0; i < p->plan_count; i++) {
        Depth3ParticleEmission e = p->plan[i];   /* a copy: written back at its new place */
        const Uint32 skip = SDL_min(over, e.count);
        over -= skip;
        if (skip == e.count) continue;
        e.count -= skip;
        e.index_base += skip;
        e.first = first;
        first += e.count;
        p->plan[kept++] = e;
    }
    p->plan_count = kept;
    return first;
}

/* The births of this frame remembered, the dead ones forgotten, the live stretch worked out. */
static void update_ring(struct Depth3ParticlePass *p, Uint32 made, Uint64 dead_after)
{
    const Uint64 first_new = p->total;
    p->total += made;
    p->emitted += made;
    if (made > 0) {
        if (p->birth_count == DEPTH3_PARTICLES_HISTORY) {   /* full: merged into the newest, kept as long as either */
            Depth3ParticleBirths *last = &p->births[(p->birth_head + p->birth_count - 1u) % DEPTH3_PARTICLES_HISTORY];
            last->dead = SDL_max(last->dead, dead_after);
        } else {
            p->births[(p->birth_head + p->birth_count) % DEPTH3_PARTICLES_HISTORY] = (Depth3ParticleBirths){ first_new, dead_after };
            p->birth_count++;
        }
    }
    while (p->birth_count > 0 && p->births[p->birth_head].dead < p->now) {   /* all of them dead before this tick */
        p->birth_head = (p->birth_head + 1u) % DEPTH3_PARTICLES_HISTORY;
        p->birth_count--;
    }
    const Uint64 alive = p->birth_count > 0 ? p->births[p->birth_head].first : p->total;
    Uint64 first = SDL_max(alive, p->live_first);
    if (p->total - first > (Uint64)DEPTH3_PARTICLES_MAX) {   /* more may be alive than the ring holds: the oldest written over */
        p->cut += p->total - (Uint64)DEPTH3_PARTICLES_MAX - first;
        first = p->total - (Uint64)DEPTH3_PARTICLES_MAX;
    }
    p->live_first = first;
    p->in_flight = (Uint32)(p->total - first);
    p->first_slot = (Uint32)(first % (Uint64)DEPTH3_PARTICLES_MAX);
}

bool depth3_particles_advance(Depth3 *d)
{
    return d->particles != NULL && depth3_particles_advance_pass(d->particles);
}

bool depth3_particles_advance_pass(struct Depth3ParticlePass *p)
{
    p->plan_count = 0;
    p->steps = p->born = p->in_flight = 0;
    p->dropped = p->refused;
    if (!p->clocked) return false;   /* a frame with no clock: nothing stepped, nothing drawn */
    p->steps = frame_steps(p);
    const Uint64 from = p->next;
    int slots[DEPTH3_PARTICLES_MAX_EMITTERS];
    for (Uint32 i = 0; i < p->call_count; i++) {
        slots[i] = kind_slot(p, &p->calls[i], from);
        if (slots[i] < 0) p->dropped++;
    }
    Uint32 made = 0;
    Uint64 dead_after = 0;
    for (Uint32 s = 0; s < p->steps; s++) {
        const Uint64 tick = from + s;
        for (Uint32 i = 0; i < p->call_count; i++) {
            const Depth3ParticleCall *c = &p->calls[i];
            if (slots[i] < 0) continue;
            const Uint32 count = c->stream ? depth3_particles_stream_count(c->rate, c->emit.seed, tick) : (c->tick == tick ? c->count : 0u);
            if (count == 0 || !add_emission(p, c, (Uint32)slots[i], count, s, tick, made)) continue;
            made += count;
            const Uint64 until = tick + life_ticks(c->life_max);
            p->kind_until[slots[i]] = SDL_max(p->kind_until[slots[i]], until);
            dead_after = SDL_max(dead_after, until);
        }
    }
    p->next = p->now + 1u;
    made = trim_plan(p, made);
    p->born = made;
    update_ring(p, made, dead_after);
    return p->in_flight > 0;
}

Uint32 depth3_particles_stream_count(float rate, Uint32 seed, Uint64 tick)
{
    if (!(rate > 0.0f)) return 0;
    /* In doubles: rate x dt x tick for a tick of 10^9 still has its fraction right. */
    const double phase = (double)(depth3_particles_hash(seed, 0x5157EA11u) >> 8) / 16777216.0;
    const double per_tick = (double)rate * (double)GAME_TICK_DT;
    const double a = SDL_floor(per_tick * (double)tick + phase), b = SDL_floor(per_tick * (double)(tick + 1u) + phase);
    return (Uint32)SDL_min(b - a, (double)DEPTH3_PARTICLES_MAX);
}

/* ---- What the GPU is given ---------------------------------------------------- */

Uint32 depth3_particles_pack(const struct Depth3ParticlePass *p, float (*rows)[4])
{
    SDL_memcpy(rows, p->kinds, sizeof p->kinds);   /* every kind's rows, set or not: a kind is read by its slot */
    Uint32 r = DEPTH3_PARTICLES_KINDS * DEPTH3_PARTICLES_KIND_ROWS;
    for (Uint32 i = 0; i < p->plan_count; i++) {
        const Depth3ParticleEmission *e = &p->plan[i];
        SDL_memcpy(rows[r++], e->at, sizeof e->at);
        SDL_memcpy(rows[r++], e->dir, sizeof e->dir);
        SDL_memcpy(rows[r++], e->speed, sizeof e->speed);
        SDL_memcpy(rows[r++], e->base, sizeof e->base);
        SDL_memcpy(rows[r++], e->tint, sizeof e->tint);
        set4(rows[r++], float_of(e->first), float_of(e->count), float_of(e->kind), float_of(e->step));   /* integers as their bits */
        set4(rows[r++], float_of(e->seed), float_of(e->index_base), 0.0f, 0.0f);
    }
    return r;
}

void depth3_particles_block(const struct Depth3ParticlePass *p, const Depth3Scene *scene, Uint32 width, Uint32 height,
                            bool collide, Depth3ParticlesUniforms *out)
{
    SDL_zerop(out);
    /* The camera's scales as depth3_view_projection makes them, for this picture's shape. */
    const float sx = 1.0f / SDL_tanf(scene->fov_x * 0.5f);
    const float sy = sx * (float)width / (float)SDL_max(height, 1u);
    const Basis3 *v = &scene->view;
    set4(out->eye_near, scene->eye.x, scene->eye.y, scene->eye.z, SDL_max(scene->near, 1e-6f));
    set4(out->right_sx, v->right.x, v->right.y, v->right.z, sx);
    set4(out->up_sy, v->up.x, v->up.y, v->up.z, sy);
    set4(out->fwd_dt, v->forward.x, v->forward.y, v->forward.z, GAME_TICK_DT);
    /* Drawn (alpha - 1) ticks from the last stepped: between the tick before it and it, as a World draws
     * everything else (prev + (now - prev) x alpha). Never before a particle's birth: after its first step
     * its age is a tick at least. */
    set4(out->frame, (float)width, (float)height, (p->alpha - 1.0f) * GAME_TICK_DT, collide ? 1.0f : 0.0f);
    out->ring[0] = p->first_slot;
    out->ring[1] = p->in_flight;
    out->ring[2] = p->born;
    out->ring[3] = DEPTH3_PARTICLES_MAX;
    out->plan[0] = p->steps;
    out->plan[1] = p->plan_count;
    out->plan[2] = DEPTH3_PARTICLES_KINDS * DEPTH3_PARTICLES_KIND_ROWS;
}

/* ---- Presets and ready-made calls ---------------------------------------------- */

Depth3ParticleKind depth3_particles_preset(Depth3ParticlePreset preset)
{
    Depth3ParticleKind k;
    SDL_zero(k);   /* a preset not in the list: a zeroed kind, which makes nothing */
    switch (preset) {
    case DEPTH3_PARTICLES_SMOKE:
        k = (Depth3ParticleKind){ .life_min = 4.0f, .life_max = 6.0f, .size_start = 0.25f, .size_end = 1.3f,
            .color_start = { 0.10f, 0.10f, 0.10f, 0.75f }, .color_end = { 0.45f, 0.45f, 0.47f, 0.0f }, .fade_in = 0.08f,
            .gravity = { 0.0f, 0.35f, 0.0f }, .drag = 0.6f, .wind = { 0.25f, 0.0f, 0.0f }, .hit = DEPTH3_PARTICLE_PASS,
            .mode = DEPTH3_BLEND_ALPHA, .profile = DEPTH3_BLEND_PUFF, .param = 0.8f, .soft = 0.5f, .spin = 0.3f, .lamps = true };
        break;
    case DEPTH3_PARTICLES_SPARKS:
        k = (Depth3ParticleKind){ .life_min = 0.8f, .life_max = 1.6f, .size_start = 0.03f, .size_end = 0.015f,
            .color_start = { 6.0f, 3.0f, 1.0f, 1.0f }, .color_end = { 2.0f, 0.25f, 0.05f, 0.0f },
            .gravity = { 0.0f, -9.81f, 0.0f }, .drag = 0.4f, .hit = DEPTH3_PARTICLE_BOUNCE, .bounce = 0.45f, .friction = 0.25f,
            .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_GLOW, .soft = 0.05f, .stretch = 0.03f };
        break;
    case DEPTH3_PARTICLES_DUST:
        k = (Depth3ParticleKind){ .life_min = 1.5f, .life_max = 3.0f, .size_start = 0.12f, .size_end = 0.6f,
            .color_start = { 0.55f, 0.48f, 0.38f, 0.55f }, .color_end = { 0.6f, 0.55f, 0.45f, 0.0f }, .fade_in = 0.05f,
            .gravity = { 0.0f, -1.5f, 0.0f }, .drag = 2.0f, .hit = DEPTH3_PARTICLE_BOUNCE, .bounce = 0.1f, .friction = 0.6f,
            .mode = DEPTH3_BLEND_ALPHA, .profile = DEPTH3_BLEND_PUFF, .param = 0.7f, .soft = 0.3f, .spin = 0.5f, .lamps = true };
        break;
    case DEPTH3_PARTICLES_BLOOD:
        k = (Depth3ParticleKind){ .life_min = 0.6f, .life_max = 1.2f, .size_start = 0.035f, .size_end = 0.025f,
            .color_start = { 0.45f, 0.02f, 0.02f, 0.95f }, .color_end = { 0.3f, 0.01f, 0.01f, 0.8f },
            .gravity = { 0.0f, -9.81f, 0.0f }, .drag = 0.3f, .hit = DEPTH3_PARTICLE_DIE,
            .mode = DEPTH3_BLEND_ALPHA, .profile = DEPTH3_BLEND_GLOW, .soft = 0.02f, .stretch = 0.02f, .lamps = true };
        break;
    case DEPTH3_PARTICLES_FLASH:
        k = (Depth3ParticleKind){ .life_min = 0.05f, .life_max = 0.05f, .size_start = 0.22f, .size_end = 0.34f,
            .color_start = { 8.0f, 5.5f, 2.0f, 1.0f }, .color_end = { 8.0f, 5.5f, 2.0f, 0.0f },
            .hit = DEPTH3_PARTICLE_PASS, .mode = DEPTH3_BLEND_ADD, .profile = DEPTH3_BLEND_FLASH, .soft = 0.1f };
        break;
    }
    return k;
}

void depth3_particles_smoke(Depth3 *d, Vec3 at, float rate, Color color, Uint32 seed)
{
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_SMOKE);
    k.color_start = color;
    k.color_end = (Color){ SDL_min(color.r * 2.0f + 0.25f, 1.0f), SDL_min(color.g * 2.0f + 0.25f, 1.0f),
                           SDL_min(color.b * 2.0f + 0.25f, 1.0f), 0.0f };   /* paling as it thins away */
    const Depth3ParticleEmit e = { .at = at, .radius = 0.15f, .direction = { 0, 1, 0 }, .spread = 0.35f,
                                   .speed_min = 0.4f, .speed_max = 0.8f, .seed = seed };
    (void)depth3_particles_stream(d, &k, &e, rate);
}

void depth3_particles_sparks(Depth3 *d, Vec3 at, Vec3 direction, Uint32 count, Color color, Uint64 tick)
{
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_SPARKS);
    k.color_start = color;
    k.color_end = (Color){ color.r * 0.35f, color.g * 0.08f, color.b * 0.05f, 0.0f };   /* cooling to a dull red */
    const Depth3ParticleEmit e = { .at = at, .radius = 0.03f, .direction = direction, .spread = 0.6f,
                                   .speed_min = 2.5f, .speed_max = 6.0f, .seed = 1u };
    (void)depth3_particles_burst(d, &k, &e, count, tick);
}

void depth3_particles_dust(Depth3 *d, Vec3 at, Uint32 count, Color color, Uint64 tick)
{
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_DUST);
    k.color_start = color;
    k.color_end = (Color){ color.r, color.g, color.b, 0.0f };
    const Depth3ParticleEmit e = { .at = at, .radius = 0.2f, .direction = { 0, 1, 0 }, .spread = 1.4f,
                                   .speed_min = 0.6f, .speed_max = 2.0f, .seed = 2u };
    (void)depth3_particles_burst(d, &k, &e, count, tick);
}

void depth3_particles_blood(Depth3 *d, Vec3 at, Vec3 direction, Uint32 count, Color color, Uint64 tick)
{
    Depth3ParticleKind k = depth3_particles_preset(DEPTH3_PARTICLES_BLOOD);
    k.color_start = color;
    k.color_end = (Color){ color.r * 0.7f, color.g * 0.7f, color.b * 0.7f, color.a * 0.8f };   /* darkening as it flies */
    const Depth3ParticleEmit e = { .at = at, .radius = 0.05f, .direction = direction, .spread = 0.7f,
                                   .speed_min = 1.0f, .speed_max = 3.5f, .seed = 3u };
    (void)depth3_particles_burst(d, &k, &e, count, tick);
}

void depth3_particles_muzzle(Depth3 *d, Vec3 at, Vec3 direction, Color color, Uint64 tick)
{
    Depth3ParticleKind flash = depth3_particles_preset(DEPTH3_PARTICLES_FLASH);
    flash.color_start = color;
    flash.color_end = (Color){ color.r, color.g, color.b, 0.0f };
    const Depth3ParticleEmit f = { .at = at, .direction = direction, .seed = 4u };
    (void)depth3_particles_burst(d, &flash, &f, 1, tick);
    const Depth3ParticleKind sparks = depth3_particles_preset(DEPTH3_PARTICLES_SPARKS);   /* the preset's own colours */
    const Depth3ParticleEmit s = { .at = at, .direction = direction, .spread = 0.25f, .speed_min = 6.0f, .speed_max = 12.0f,
                                   .size = 0.7f, .seed = 5u };
    (void)depth3_particles_burst(d, &sparks, &s, 6, tick);
}
