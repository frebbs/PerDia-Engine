/* =============================================================================
 * systems/hazards3d.c: explosive barrels and blasts (see systems/hazards3d.h)
 *
 * A tick takes every barrel whose fuse has run out off the pool before any
 * of them goes off, so no blast can find another of the same tick standing,
 * and a fuse is only ever shortened: the outcome does not hang on the
 * pool's order. The effects, sounds and bodies are left to the game
 * (events out, a damage callback).
 * ============================================================================= */
#include "systems/hazards3d.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"   /* Ray3, Aabb3, ray3_aabb */

Hazards3Config hazards3_config_default(void)
{
    return (Hazards3Config){ .health = 20, .half_width = 0.34f, .height = 1.0f, .blast_radius = 5.0f,
                             .blast_damage = 90.0f, .shot_fuse = 0.15f, .chain_delay = 0.25f };
}

void hazards3_init(Hazards3 *h, const Hazards3Config *cfg)
{
    SDL_memset(h, 0, sizeof *h);
    h->cfg = cfg != NULL ? *cfg : hazards3_config_default();
}

int hazards3_add(Hazards3 *h, Vec3 foot, int kind)
{
    if (h->count >= HAZARDS3_MAX) {
        h->dropped++;
        return -1;
    }
    h->barrels[h->count] = (Barrel3){ .active = true, .pos = foot, .health = h->cfg.health, .kind = kind };
    return h->count++;
}

static void emit(Hazards3 *h, Hazard3EventKind kind, int barrel, Blast3 blast)
{
    if (h->event_count >= HAZARDS3_EVENTS) {
        h->dropped++;
        return;
    }
    h->events[h->event_count++] = (Hazard3Event){ kind, barrel, blast };
}

Vec3 hazards3_centre(const Hazards3 *h, int i)
{
    if (i < 0 || i >= h->count) return vec3(0, 0, 0);   /* no such barrel: the origin */
    return vec3_add(h->barrels[i].pos, vec3(0, h->cfg.height * 0.5f, 0));
}

void hazards3_box(const Hazards3 *h, int i, Vec3 *lo, Vec3 *hi)
{
    if (i < 0 || i >= h->count) {   /* no such barrel: an empty box at the origin */
        *lo = *hi = vec3(0, 0, 0);
        return;
    }
    const Vec3 p = h->barrels[i].pos;
    const float w = h->cfg.half_width;
    *lo = vec3(p.x - w, p.y, p.z - w);
    *hi = vec3(p.x + w, p.y + h->cfg.height, p.z + w);
}

void hazards3_ignite(Hazards3 *h, int i, float seconds)
{
    if (i < 0 || i >= h->count || !h->barrels[i].active) return;
    Barrel3 *b = &h->barrels[i];
    seconds = SDL_max(seconds, 0.0f);
    if (!b->lit) {
        b->lit = true;
        b->fuse = seconds;
        emit(h, HAZARD3_EV_LIT, i, (Blast3){ .pos = hazards3_centre(h, i), .barrel = i, .source = -1 });
    } else if (seconds < b->fuse) {
        b->fuse = seconds;   /* the nearer blast wins */
    }
}

void hazards3_hurt(Hazards3 *h, int i, int amount)
{
    if (i < 0 || i >= h->count || amount <= 0 || !h->barrels[i].active) return;
    Barrel3 *b = &h->barrels[i];
    b->health -= amount;
    b->hurt_flash = 1.0f;
    if (b->health <= 0) hazards3_ignite(h, i, h->cfg.shot_fuse);
}

float hazards3_falloff(float dist, float radius)
{
    return SDL_clamp(1.0f - dist / SDL_max(radius, 0.001f), 0.0f, 1.0f);
}

float hazards3_box_distance(Vec3 p, Vec3 lo, Vec3 hi)
{
    const Vec3 q = vec3(SDL_clamp(p.x, lo.x, hi.x), SDL_clamp(p.y, lo.y, hi.y), SDL_clamp(p.z, lo.z, hi.z));
    return vec3_length(vec3_sub(p, q));
}

int hazards3_damage_to_box(const Blast3 *b, Vec3 lo, Vec3 hi)
{
    return (int)(b->damage * hazards3_falloff(hazards3_box_distance(b->pos, lo, hi), b->radius) + 0.5f);
}

static bool open_line(const Hazards3World *w, Vec3 from, Vec3 to)
{
    return w == NULL || w->open_line == NULL || w->open_line(w->user, from, to);
}

bool hazards3_reaches(const Hazards3World *w, Vec3 from, Vec3 lo, Vec3 hi)
{
    const Vec3 mid = vec3_scale(vec3_add(lo, hi), 0.5f);
    return open_line(w, from, mid) || open_line(w, from, vec3(mid.x, hi.y - 0.1f, mid.z));
}

/* A blast: its event, the game's damage, and the barrels it lights. */
static void go_off(Hazards3 *h, const Hazards3World *w, const Blast3 *b)
{
    emit(h, HAZARD3_EV_BLAST, b->barrel, *b);
    if (w != NULL && w->damage != NULL) w->damage(w->user, b);
    for (int i = 0; i < h->count; i++) {
        if (!h->barrels[i].active) continue;
        const Vec3 c = hazards3_centre(h, i);
        const float dist = SDL_max(0.0f, vec3_length(vec3_sub(c, b->pos)) - h->cfg.half_width);
        if (dist > b->radius || !open_line(w, b->pos, c)) continue;
        hazards3_ignite(h, i, h->cfg.chain_delay * (0.5f + dist / SDL_max(b->radius, 0.001f)));
    }
}

void hazards3_blast(Hazards3 *h, const Hazards3World *w, Vec3 pos, float radius, float damage, int source)
{
    if (radius <= 0.0f) return;
    const Blast3 b = { pos, radius, damage, -1, source };
    go_off(h, w, &b);
}

/* The tick before's events go; the ones added since (hazards3_hurt and the
 * like between ticks) move to the front of the list and stay. memmove, not
 * memcpy: the two ranges may overlap. */
static void drop_read_events(Hazards3 *h)
{
    const int read = SDL_clamp(h->ticked_events, 0, h->event_count);
    const int kept = h->event_count - read;
    if (read > 0 && kept > 0) SDL_memmove(h->events, h->events + read, (size_t)kept * sizeof h->events[0]);
    h->event_count = kept;
}

void hazards3_tick(Hazards3 *h, const Hazards3World *w, float dt)
{
    drop_read_events(h);
    bool due[HAZARDS3_MAX] = { false };   /* this tick's blasts: on the stack, cleared each tick */
    for (int i = 0; i < h->count; i++) {
        Barrel3 *b = &h->barrels[i];
        if (!b->active) continue;
        b->hurt_flash = SDL_max(0.0f, b->hurt_flash - dt * 4.0f);
        if (!b->lit) continue;
        b->fuse -= dt;
        due[i] = b->fuse <= 0.0f;
    }
    /* First every one of them off the pool, then each goes off, in pool order. */
    for (int i = 0; i < h->count; i++) {
        if (due[i]) h->barrels[i].active = false;
    }
    for (int i = 0; i < h->count; i++) {
        if (!due[i]) continue;
        const Blast3 b = { hazards3_centre(h, i), h->cfg.blast_radius, h->cfg.blast_damage, i, -1 };
        go_off(h, w, &b);
    }
    h->ticked_events = h->event_count;
}

int hazards3_ray(const Hazards3 *h, Vec3 a, Vec3 b, float *t, Vec3 *normal)
{
    const Vec3 along = vec3_sub(b, a);
    const float len = vec3_length(along);
    if (len <= 1e-5f) return -1;
    const Ray3 ray = { .origin = a, .dir = vec3_scale(along, 1.0f / len) };   /* dir of length 1: hit.t is a distance */
    int best = -1;
    float best_t = len;
    for (int i = 0; i < h->count; i++) {
        if (!h->barrels[i].active) continue;
        Aabb3 box;
        hazards3_box(h, i, &box.min, &box.max);
        Hit3 hit;
        if (ray3_aabb(ray, box, &hit) && hit.t >= 0.0f && hit.t < best_t) {
            best = i;
            best_t = hit.t;
            if (normal != NULL) *normal = hit.normal;
        }
    }
    if (best >= 0 && t != NULL) *t = best_t / len;
    return best;
}

void hazards3_trace_box(const Hazards3 *h, Trace3 *t, int first_hit, Vec3 start, Vec3 end, Vec3 half)
{
    for (int i = 0; i < h->count && !t->all_solid; i++) {
        if (!h->barrels[i].active) continue;
        Brush3 box;   /* the barrel's box as a brush, made on the stack for this trace */
        hazards3_box(h, i, &box.mins, &box.maxs);
        /* The quick test first, on the box alone: only a barrel the move may touch is made into
         * a brush (its six planes), so a pool of many barrels costs little per trace. */
        if (!brush3_trace_may_touch(&box, start, end, half)) continue;
        const Vec3 lo = box.mins, hi = box.maxs;
        brush3_box(&box, lo, hi, 0);
        brush3_trace_clip(t, &box, first_hit + i, start, end, half);
    }
}
