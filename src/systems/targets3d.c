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

/* The BROAD PHASE of targets3_on_line: a sphere round each kind's box (the
 * walkers' from walkers3_bound, the units' round their config's box), made
 * once a call. A target whose sphere the line misses is not given its box. */
typedef struct Bounds {
    float rise[WALKERS3_KINDS], radius[WALKERS3_KINDS];   /* walkers: the middle above the feet, and the radius */
    Vec3  middle[UNITS3_KINDS];                           /* units: the middle from its pos ... */
    float unit_radius[UNITS3_KINDS];                      /* ... and the radius */
} Bounds;

static void bounds_make(const Targets3 *tg, Bounds *b)
{
    for (int k = 0; k < WALKERS3_KINDS; k++) walkers3_bound(tg->walkers, tg->walker_world, k, &b->rise[k], &b->radius[k]);
    for (int k = 0; k < UNITS3_KINDS; k++) {
        b->middle[k] = tg->units->kinds[k].box_centre;
        b->unit_radius[k] = vec3_length(tg->units->kinds[k].box_half);
    }
}

/* The line a -> a + dir * len, for the sphere test, written out in floats.
 * The loops below read the pools' fields straight, not through
 * targets3_alive and targets3_kind: a target that is missed costs a few
 * multiplications and one call (a Debug build calls even an inline
 * function, and these loops run for every target of every line). */
typedef struct Line {
    float ax, ay, az, dx, dy, dz;
    float inv_dd;   /* 1 / dot(dir, dir); 0: a line of no length, every box is tried */
} Line;

/* True if the line passes within 'r' of (mx, my, mz) (r a little grown, for
 * rounding), up to 'len' along it; always true for a line of no length. */
static bool line_near_point(const Line *l, float len, float mx, float my, float mz, float r)
{
    if (l->inv_dd == 0.0f) return true;
    const float tx = mx - l->ax, ty = my - l->ay, tz = mz - l->az;
    float along = (tx * l->dx + ty * l->dy + tz * l->dz) * l->inv_dd;   /* the line's nearest point to the middle */
    along = along < 0.0f ? 0.0f : along > len ? len : along;
    const float gx = tx - l->dx * along, gy = ty - l->dy * along, gz = tz - l->dz * along;
    r += 1e-3f + 1e-4f * r;
    return gx * gx + gy * gy + gz * gz <= r * r;
}

/* The NARROW phase for target t: its box, struck before 'len'? Then it is the nearest so far. */
static void try_box(const Targets3 *tg, int t, Vec3 a, Vec3 dir, float *len, int *best)
{
    Aabb3 box;
    targets3_box(tg, t, &box.min, &box.max);
    Hit3 hit;
    if (ray3_aabb((Ray3){ a, dir }, box, &hit) && hit.t >= 0.0f && hit.t < *len) {
        *len = hit.t;
        *best = t;
    }
}

int targets3_on_line(const Targets3 *tg, Vec3 a, Vec3 dir, float len, float *dist)
{
    Bounds b;
    bounds_make(tg, &b);
    const float dd = vec3_dot(dir, dir);
    const Line l = { a.x, a.y, a.z, dir.x, dir.y, dir.z, dd > 0.0f ? 1.0f / dd : 0.0f };
    int best = -1;
    /* In number order, walkers then units, as before the broad phase: a tie keeps the lower number. */
    for (int t = 0; t < WALKERS3_MAX; t++) {
        const Walker3 *m = &tg->walkers->items[t];
        if (!m->active || m->state == WALKER3_DEAD || m->held) continue;   /* a held one is out of the game */
        const int k = m->kind < 0 ? 0 : m->kind >= WALKERS3_KINDS ? WALKERS3_KINDS - 1 : m->kind;
        if (!line_near_point(&l, len, m->body.pos.x, m->body.pos.y + b.rise[k], m->body.pos.z, b.radius[k])) continue;
        try_box(tg, t, a, dir, &len, &best);
    }
    for (int i = 0; i < UNITS3_MAX; i++) {
        const Unit3 *u = &tg->units->items[i];
        if (!u->active || u->state == UNIT3_DEAD) continue;
        const int k = u->kind < 0 ? 0 : u->kind >= UNITS3_KINDS ? UNITS3_KINDS - 1 : u->kind;
        const Vec3 mid = b.middle[k];
        if (!line_near_point(&l, len, u->pos.x + mid.x, u->pos.y + mid.y, u->pos.z + mid.z, b.unit_radius[k])) continue;
        try_box(tg, WALKERS3_MAX + i, a, dir, &len, &best);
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
