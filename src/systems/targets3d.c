/* =============================================================================
 * systems/targets3d.c: walkers and units under one numbering (see systems/targets3d.h)
 * ============================================================================= */
#include "systems/targets3d.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"   /* Ray3, Aabb3, ray3_aabb */

/* The unit behind target 't', or -1 for a walker or a number out of range. */
static int unit_of(int t)
{
    return (t >= WALKERS3_MAX && t < TARGETS3_MAX) ? t - WALKERS3_MAX : -1;
}

static bool is_walker(int t)
{
    return t >= 0 && t < WALKERS3_MAX;
}

bool targets3_alive(const Targets3 *tg, int t)
{
    if (is_walker(t)) return walker3_alive(&tg->walkers->items[t]);
    const int u = unit_of(t);
    return u >= 0 && unit3_alive(&tg->units->items[u]);
}

int targets3_kind(const Targets3 *tg, int t)
{
    if (is_walker(t)) return SDL_clamp(tg->walkers->items[t].kind, 0, WALKERS3_KINDS - 1);
    const int u = unit_of(t);
    return u >= 0 ? SDL_clamp(tg->units->items[u].kind, 0, UNITS3_KINDS - 1) : 0;
}

Vec3 targets3_pos(const Targets3 *tg, int t)
{
    if (is_walker(t)) return tg->walkers->items[t].body.pos;
    const int u = unit_of(t);
    return u >= 0 ? tg->units->items[u].pos : vec3(0.0f, 0.0f, 0.0f);
}

void targets3_box(const Targets3 *tg, int t, Vec3 *lo, Vec3 *hi)
{
    if (is_walker(t)) {
        walkers3_box(tg->walkers, tg->walker_world, t, lo, hi);
        return;
    }
    units3_box(tg->units, unit_of(t), lo, hi);   /* a number out of range gives units3_box a -1: the empty box */
}

Vec3 targets3_centre(const Targets3 *tg, int t)
{
    if (is_walker(t) && tg->aim_height != NULL && tg->aim_height_count > 0) {
        const float h = tg->aim_height[SDL_clamp(targets3_kind(tg, t), 0, tg->aim_height_count - 1)];
        return vec3_add(tg->walkers->items[t].body.pos, vec3(0.0f, h, 0.0f));
    }
    Vec3 lo, hi;
    targets3_box(tg, t, &lo, &hi);
    return vec3_scale(vec3_add(lo, hi), 0.5f);
}

int targets3_on_line(const Targets3 *tg, Vec3 a, Vec3 dir, float len, float *dist)
{
    int best = -1;
    for (int t = 0; t < TARGETS3_MAX; t++) {
        if (!targets3_alive(tg, t)) continue;
        Aabb3 box;
        targets3_box(tg, t, &box.min, &box.max);
        Hit3 hit;
        if (ray3_aabb((Ray3){ a, dir }, box, &hit) && hit.t >= 0.0f && hit.t < len) {
            len = hit.t;
            best = t;
        }
    }
    *dist = len;
    return best;
}

bool targets3_hurt(Walkers3 *walkers, Units3 *units, int t, int amount, Vec3 dir)
{
    if (is_walker(t)) return walkers3_hurt(walkers, t, amount, dir);
    const int u = unit_of(t);
    return u >= 0 && units3_hurt(units, u, amount, dir);
}
