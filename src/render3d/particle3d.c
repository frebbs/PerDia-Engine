/* =============================================================================
 * render3d/particle3d.c: sparks, glows and smoke in a 3D view
 *
 * The pool, the tick, the drawing and a few ready-made effects (see
 * particle3d.h). Every effect takes its randomness from the pool's own Rng.
 * ============================================================================= */

#include "render3d/particle3d.h"

void particles3_init(Particles3 *ps, Uint64 seed)
{
    SDL_memset(ps, 0, sizeof *ps);
    rng_seed(&ps->rng, seed, 3u);
}

void particles3_clear(Particles3 *ps)
{
    for (int i = 0; i < PARTICLE3_MAX; i++) ps->items[i].alive = false;
}

Particle3 *particle3_spawn(Particles3 *ps, Particle3Kind kind, Vec3 pos)
{
    /* From the cursor on, the first free slot: the search usually ends at once. */
    for (int n = 0; n < PARTICLE3_MAX; n++) {
        const int i = (ps->cursor + n) % PARTICLE3_MAX;
        Particle3 *p = &ps->items[i];
        if (p->alive) continue;
        SDL_memset(p, 0, sizeof *p);
        p->alive = true;
        p->kind = kind;
        p->pos = p->prev_pos = pos;
        p->life = 1.0f;
        p->grow = 1.0f;
        p->color = (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
        ps->cursor = (i + 1) % PARTICLE3_MAX;
        return p;
    }
    return NULL;
}

void particles3_update(Particles3 *ps, float dt, Particle3Ground ground, const void *ground_ctx)
{
    for (int i = 0; i < PARTICLE3_MAX; i++) {
        Particle3 *p = &ps->items[i];
        if (!p->alive) continue;
        p->age += dt;
        if (p->age >= p->life) {
            p->alive = false;
            continue;
        }
        p->prev_pos = p->pos;
        p->vel.y -= p->gravity * dt;
        p->vel = vec3_scale(p->vel, SDL_max(0.0f, 1.0f - p->drag * dt));
        p->pos = vec3_add(p->pos, vec3_scale(p->vel, dt));
        if (ground == NULL) continue;
        const float floor = ground(ground_ctx, p->pos.x, p->pos.z);
        if (p->pos.y >= floor) continue;
        if (p->kind == PARTICLE3_SMOKE) {   /* smoke settles on the ground */
            p->pos.y = floor;
            p->vel.y = 0.0f;
        } else {
            p->alive = false;
        }
    }
}

int particles3_alive(const Particles3 *ps)
{
    int n = 0;
    for (int i = 0; i < PARTICLE3_MAX; i++) n += ps->items[i].alive ? 1 : 0;
    return n;
}

static Vec3 drawn_at(const Particle3 *p, float alpha)
{
    return vec3_lerp(p->prev_pos, p->pos, alpha);
}

int particles3_add_to_painter(const Particles3 *ps, Painter3 *p, const View3 *v, Uint16 kind, float bias, float alpha)
{
    int added = 0;
    for (int i = 0; i < PARTICLE3_MAX; i++) {
        const Particle3 *q = &ps->items[i];
        if (!q->alive) continue;
        const float depth = view3_depth(v, drawn_at(q, alpha));
        if (depth < v->near) continue;
        if (painter3_add(p, depth - bias, kind, (Uint32)i)) added++;
    }
    return added;
}

/* Puts a world point on the screen through whichever camera is drawing:
 * a View3 or a View3R. A FUNCTION POINTER: the drawing below is written
 * once and handed the right projection with its camera as 'const void *'. */
typedef bool (*Project3Fn)(const void *view, Vec3 p, Vec2 *screen, float *depth);

static bool project_flat(const void *view, Vec3 p, Vec2 *screen, float *depth)
{
    return view3_project((const View3 *)view, p, screen, depth);
}

static bool project_roll(const void *view, Vec3 p, Vec2 *screen, float *depth)
{
    return view3r_project((const View3R *)view, p, screen, depth);
}

/* One particle, through 'project' and its 'view'; 'base' gives the scale
 * (view3_scale) and the near plane (the View3 itself, or a View3R's base). */
static void draw_one(const Particle3 *p, Renderer *r, Project3Fn project, const void *view, const View3 *base,
                     float alpha, float (*fog)(float depth))
{
    const Vec3 at = drawn_at(p, alpha);
    Vec2 s;
    float depth = 1.0f;
    if (!project(view, at, &s, &depth)) return;
    const float t = SDL_clamp(p->age / SDL_max(p->life, 0.001f), 0.0f, 1.0f);   /* 0 at birth, 1 at death */
    const float dim = fog != NULL ? fog(depth) : 1.0f;
    const float k = view3_scale(base, depth);
    Color c = p->color;
    switch (p->kind) {
    case PARTICLE3_SPARK: {
        /* A streak from where it was 40 ms ago to where it is. */
        Vec2 tail;
        if (!project(view, vec3_sub(at, vec3_scale(p->vel, 0.04f)), &tail, NULL)) return;
        c = color_scale(c, (1.0f - t) * dim);
        renderer_line(r, tail, s, SDL_max(1.0f, p->size * k), c);
        break;
    }
    case PARTICLE3_GLOW:
        c = color_scale(c, (1.0f - t) * dim);
        renderer_glow(r, s, SDL_max(1.5f, p->size * k * (1.0f - 0.6f * t)), c);
        break;
    case PARTICLE3_SMOKE:
        c.a *= (1.0f - t) * dim;   /* fades out; the colour itself stays dim */
        renderer_glow(r, s, SDL_max(2.0f, p->size * k * (1.0f + (p->grow - 1.0f) * t)), c);
        break;
    }
}

void particle3_draw(const Particles3 *ps, int index, Renderer *r, const View3 *v, float alpha, float (*fog)(float depth))
{
    if (index < 0 || index >= PARTICLE3_MAX || !ps->items[index].alive) return;
    draw_one(&ps->items[index], r, project_flat, v, v, alpha, fog);
}

void particle3_draw_roll(const Particles3 *ps, int index, Renderer *r, const View3R *v, float alpha, float (*fog)(float depth))
{
    if (index < 0 || index >= PARTICLE3_MAX || !ps->items[index].alive) return;
    draw_one(&ps->items[index], r, project_roll, v, &v->base, alpha, fog);
}

void particles3_draw_all(const Particles3 *ps, Renderer *r, const View3 *v, float alpha, float (*fog)(float depth))
{
    for (int i = 0; i < PARTICLE3_MAX; i++) particle3_draw(ps, i, r, v, alpha, fog);
}

/* A direction picked at random, upwards by 'lift' (0: any, 1: only up). */
static Vec3 random_direction(Rng *rng, float lift)
{
    const float a = rng_float01(rng) * 2.0f * SDL_PI_F;
    const float y = lift + (1.0f - lift) * (rng_float01(rng) * 2.0f - 1.0f);
    const float flat = SDL_sqrtf(SDL_max(0.0f, 1.0f - y * y));
    return vec3(SDL_cosf(a) * flat, y, SDL_sinf(a) * flat);
}

void particles3_explosion(Particles3 *ps, Vec3 pos, Color color, float size, int count)
{
    Particle3 *f = particle3_spawn(ps, PARTICLE3_GLOW, pos);   /* the flash */
    if (f != NULL) {
        f->color = color_scale(color, 3.0f);
        f->size = size * 2.5f;
        f->life = 0.35f;
    }
    for (int k = 0; k < count; k++) {   /* sparks thrown out and up, falling back */
        Particle3 *p = particle3_spawn(ps, PARTICLE3_SPARK, pos);
        if (p == NULL) break;
        p->vel = vec3_scale(random_direction(&ps->rng, 0.3f), size * (6.0f + 10.0f * rng_float01(&ps->rng)));
        p->color = color_scale(color, 2.0f);
        p->size = size * 0.12f;
        p->life = 0.6f + 0.8f * rng_float01(&ps->rng);
        p->gravity = size * 9.0f;
        p->drag = 0.8f;
    }
    for (int k = 0; k < 6; k++) {   /* smoke rising and spreading */
        Particle3 *p = particle3_spawn(ps, PARTICLE3_SMOKE, pos);
        if (p == NULL) break;
        p->vel = vec3_scale(random_direction(&ps->rng, 0.7f), size * 1.5f);
        p->color = (Color){ 0.25f, 0.22f, 0.3f, 0.5f };
        p->size = size * 0.8f;
        p->grow = 3.0f;
        p->life = 1.5f + rng_float01(&ps->rng);
        p->drag = 1.0f;
    }
}

void particles3_exhaust(Particles3 *ps, Vec3 pos, Vec3 dir, float speed, Color color, float size, float strength)
{
    strength = SDL_clamp(strength, 0.0f, 1.0f);
    if (strength <= 0.0f || rng_float01(&ps->rng) > 0.25f + 0.75f * strength) return;   /* fewer puffs at a low throttle */
    Particle3 *p = particle3_spawn(ps, PARTICLE3_GLOW, pos);
    if (p == NULL) return;
    const Vec3 jitter = vec3_scale(random_direction(&ps->rng, 0.0f), speed * 0.15f);
    p->vel = vec3_add(vec3_scale(dir, speed * (0.7f + 0.3f * strength)), jitter);
    p->color = color_scale(color, 1.0f + strength);
    p->size = size * (0.5f + 0.5f * strength);
    p->life = 0.25f + 0.2f * rng_float01(&ps->rng);
    p->drag = 2.0f;
}

void particles3_motes(Particles3 *ps, Vec3 pos, Color color, float size, int count)
{
    for (int k = 0; k < count; k++) {
        Particle3 *p = particle3_spawn(ps, PARTICLE3_GLOW, pos);
        if (p == NULL) break;
        p->vel = vec3_add(vec3_scale(random_direction(&ps->rng, 0.0f), size * 1.5f), vec3(0.0f, size * 3.0f, 0.0f));
        p->color = color_scale(color, 1.5f);
        p->size = size;
        p->life = 1.0f + 1.5f * rng_float01(&ps->rng);
        p->drag = 0.6f;
    }
}
