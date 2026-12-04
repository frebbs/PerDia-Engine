/* =============================================================================
 * systems/pickups3d.c: the pool of pickups (see systems/pickups3d.h)
 *
 * A pickup is touched when a body's box comes within cfg.radius of its spot
 * sideways (from the nearest side of the box: a wide box reaches as far as
 * its edge) and overlaps its height. It is taken only if the game wants it;
 * a taken one waits its respawn time to come back, or leaves its slot free
 * for the next pickup added when it is gone for good.
 * ============================================================================= */
#include "systems/pickups3d.h"

#include <SDL3/SDL.h>

Pickups3Config pickups3_config_default(void)
{
    return (Pickups3Config){ .radius = 0.6f, .height = 0.8f, .bob = 0.1f, .bob_rate = 2.2f, .lift = 0.12f, .spin_rate = 1.2f };
}

void pickups3_init(Pickups3 *ps, const Pickups3Config *cfg)
{
    SDL_memset(ps, 0, sizeof *ps);
    ps->cfg = cfg != NULL ? *cfg : pickups3_config_default();
}

int pickups3_add(Pickups3 *ps, int kind, int amount, Vec3 pos, float respawn_time)
{
    int i = 0;
    while (i < ps->count && ps->items[i].active) i++;   /* the lowest free slot: one given up, or the next never used */
    if (i >= PICKUPS3_MAX) {
        ps->dropped++;
        return -1;
    }
    if (i == ps->count) ps->count++;
    ps->items[i] = (Pickup3){ .active = true, .kind = kind, .amount = amount, .pos = pos,
                              .respawn_time = SDL_max(respawn_time, 0.0f), .phase = (float)i * 1.7f };
    return i;
}

static void emit(Pickups3 *ps, Pickup3EventKind kind, int i, int body)
{
    if (ps->event_count >= PICKUPS3_EVENTS) {
        ps->dropped++;
        return;
    }
    const Pickup3 *p = &ps->items[i];
    ps->events[ps->event_count++] = (Pickup3Event){ kind, i, p->kind, p->amount, body, p->pos };
}

void pickups3_tick(Pickups3 *ps, float dt)
{
    ps->event_count = 0;
    for (int i = 0; i < ps->count; i++) {
        Pickup3 *p = &ps->items[i];
        if (!p->active || p->wait <= 0.0f) continue;
        p->wait = SDL_max(0.0f, p->wait - dt);
        if (p->wait <= 0.0f) emit(ps, PICKUP3_EV_BACK, i, -1);
    }
}

bool pickups3_present(const Pickups3 *ps, int i)
{
    return i >= 0 && i < ps->count && ps->items[i].active && ps->items[i].wait <= 0.0f;
}

bool pickups3_touches(const Pickups3 *ps, int i, Vec3 centre, Vec3 half)
{
    if (i < 0 || i >= ps->count) return false;
    const Pickup3 *p = &ps->items[i];
    /* Sideways: how far the pickup's spot is outside the box, per axis. */
    const float dx = SDL_max(0.0f, SDL_fabsf(p->pos.x - centre.x) - half.x);
    const float dz = SDL_max(0.0f, SDL_fabsf(p->pos.z - centre.z) - half.z);
    if (dx * dx + dz * dz > ps->cfg.radius * ps->cfg.radius) return false;
    /* Upright: the box's bottom..top against the pickup's foot..top. */
    return centre.y - half.y <= p->pos.y + ps->cfg.height && centre.y + half.y >= p->pos.y;
}

bool pickups3_take(Pickups3 *ps, int i, int body)
{
    if (!pickups3_present(ps, i)) return false;
    Pickup3 *p = &ps->items[i];
    if (p->respawn_time > 0.0f) p->wait = p->respawn_time;
    else p->active = false;   /* gone for good: the slot is free again */
    emit(ps, PICKUP3_EV_TAKEN, i, body);
    return true;
}

bool pickups3_remove(Pickups3 *ps, int i)
{
    if (i < 0 || i >= ps->count || !ps->items[i].active) return false;
    ps->items[i].active = false;
    ps->items[i].wait = 0.0f;
    return true;
}

int pickups3_collect(Pickups3 *ps, int body, Vec3 centre, Vec3 half, Pickups3WantFn want, void *user)
{
    int taken = 0;
    for (int i = 0; i < ps->count; i++) {
        const Pickup3 *p = &ps->items[i];
        if (!pickups3_present(ps, i) || !pickups3_touches(ps, i, centre, half)) continue;
        if (want != NULL && !want(user, body, i, p->kind, p->amount)) continue;
        if (pickups3_take(ps, i, body)) taken++;
    }
    return taken;
}

int pickups3_collect_ball(Pickups3 *ps, int body, Vec3 centre, float radius, Pickups3WantFn want, void *user)
{
    return pickups3_collect(ps, body, centre, vec3(radius, radius, radius), want, user);
}

float pickups3_bob(const Pickups3 *ps, int i, float time)
{
    const float phase = (i >= 0 && i < ps->count) ? ps->items[i].phase : 0.0f;
    return ps->cfg.lift + ps->cfg.bob * (0.5f + 0.5f * SDL_sinf(time * ps->cfg.bob_rate + phase));
}

float pickups3_spin(const Pickups3 *ps, int i, float time)
{
    const float phase = (i >= 0 && i < ps->count) ? ps->items[i].phase : 0.0f;
    return time * ps->cfg.spin_rate + phase;
}
