/* =============================================================================
 * systems/projectiles3d.c: the projectile pool's rules (see projectiles3d.h)
 *
 * Each tick, for each flying projectile:
 *   1. age it; spent (or not moving): free it, tell EXPIRED;
 *   2. the step is the line from pos to pos + vel * dt; the game's trace gives
 *      how far it gets before the level;
 *   3. the game's target callback looks for a body on that part of the line;
 *   4. a body: HIT; else a wall: BURST; else it moves on.
 * The slot is freed BEFORE the event is told, and a moving projectile's
 * prev_pos is set first, so a handler sees a consistent pool.
 * ============================================================================= */
#include "systems/projectiles3d.h"

#include <SDL3/SDL.h>

void projectiles3_clear(Projectiles3 *p)
{
    SDL_memset(p, 0, sizeof *p);   /* sizeof *p: the whole struct, not the pointer's 8 bytes */
}

int projectiles3_spawn(Projectiles3 *p, const Projectiles3Config *cfg, int kind, Vec3 from, Vec3 dir, int damage)
{
    if (kind < 0 || kind >= cfg->kind_count || kind >= PROJECTILES3_KINDS_MAX) return -1;
    for (int i = 0; i < PROJECTILES3_MAX; i++) {
        Projectile3 *s = &p->items[i];
        if (s->active) continue;
        *s = (Projectile3){ .active = true, .kind = kind, .pos = from, .prev_pos = from,
                            .vel = vec3_scale(dir, cfg->kinds[kind].speed), .damage = damage };
        return i;
    }
    return -1;   /* the pool is full: this shot is not fired */
}

int projectiles3_count(const Projectiles3 *p)
{
    int n = 0;
    for (int i = 0; i < PROJECTILES3_MAX; i++) n += p->items[i].active ? 1 : 0;
    return n;
}

/* Tells the game of an ending, if it listens. */
static void tell(const Projectiles3World *w, const Projectile3Event *ev)
{
    if (w->event != NULL) w->event(w->user, ev);
}

/* The event a projectile 's' (in slot 'slot') makes: the common fields. */
static Projectile3Event make_event(Projectile3EventKind type, int slot, const Projectile3 *s, Vec3 dir)
{
    return (Projectile3Event){ .type = type, .slot = slot, .kind = s->kind, .damage = s->damage, .target = -1, .hit = -1,
                               .pos = s->pos, .from = s->pos, .dir = dir };
}

/* One projectile's step: 'step' is the move, 'len' its length, 'dir' its direction (length 1). True if the flight ended. */
static bool step_one(Projectiles3 *p, int slot, const Projectiles3Config *cfg, const Projectiles3World *w, Vec3 step, Vec3 dir, float len)
{
    Projectile3 *s = &p->items[slot];
    const Projectiles3Kind *k = &cfg->kinds[s->kind];
    Trace3 t;   /* on the stack: filled whole by the callback, or here */
    brush3_trace_begin(&t);
    if (w->trace != NULL) w->trace(w->user, s->pos, vec3_add(s->pos, step), &t);
    const bool blocked = t.fraction < 1.0f || t.start_solid;
    const float reach = t.fraction * len;   /* how far along the step the level lets it */

    float dist = reach;
    const int target = w->target != NULL ? w->target(w->user, s->kind, s->pos, dir, reach, k->radius, &dist) : -1;
    if (target < 0 && !blocked) return false;

    /* The place: the thing struck, pulled back along the line by the stand-off (never behind where the step began). */
    Projectile3Event ev = make_event(target >= 0 ? PROJECTILE3_EV_HIT : PROJECTILE3_EV_BURST, slot, s, dir);
    ev.pos = vec3_add(s->pos, vec3_scale(dir, SDL_max(0.0f, (target >= 0 ? dist : reach) - k->stand_off)));
    if (target >= 0) {
        ev.target = target;
    } else {
        ev.hit = t.hit;
        ev.normal = t.normal;
    }
    s->active = false;
    tell(w, &ev);
    return true;
}

void projectiles3_tick(Projectiles3 *p, const Projectiles3Config *cfg, const Projectiles3World *w, float dt)
{
    for (int i = 0; i < PROJECTILES3_MAX; i++) {
        Projectile3 *s = &p->items[i];
        if (!s->active) continue;
        s->prev_pos = s->pos;
        s->age += dt;
        const Vec3 step = vec3_scale(s->vel, dt);
        const float len = vec3_length(step);
        if (s->age > cfg->kinds[s->kind].life || len <= 0.0f) {
            const Projectile3Event ev = make_event(PROJECTILE3_EV_EXPIRED, i, s, len > 0.0f ? vec3_scale(step, 1.0f / len) : vec3(0, 0, 0));
            s->active = false;
            tell(w, &ev);
            continue;
        }
        if (!step_one(p, i, cfg, w, step, vec3_scale(step, 1.0f / len), len)) s->pos = vec3_add(s->pos, step);
    }
}
