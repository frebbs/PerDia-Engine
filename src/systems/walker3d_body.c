/* =============================================================================
 * systems/walker3d_body.c: a walker's BODY (see systems/walker3d.h)
 *
 * Each kind's body is the bodies' tuning (PmoveTuning) with its own size
 * (Walker3Config.body_half_width, body_height): walker3_body_tuning makes
 * that copy, and the tick moves the walker by it (pmove3_tick), the
 * separation pushes it apart by it, and its hit box defaults to it. Here
 * too: the hit box and its bounding sphere, the separation, and the game's
 * hold and wake.
 * The map a kind walks (walker3_nav): its own (Walker3World.kind_nav), built
 * for its body, else the shared one. A map built for a bigger body is SAFE
 * for a smaller one (every node and link it has, a smaller box fits too),
 * only short of the ways that only the smaller fits through.
 * ============================================================================= */
#include "systems/walker3d_internal.h"

#include <SDL3/SDL.h>

PmoveTuning walker3_body_tuning(const Walker3Config *c, const PmoveTuning *base)
{
    PmoveTuning t = *base;   /* a copy: the caller's tuning is not changed */
    if (c->body_half_width > 0.0f) t.half_width = c->body_half_width;
    if (c->body_height > 0.0f) {
        t.height = c->body_height;
        /* Kept inside the shorter box: a crouch never taller than standing, the eye below the top. */
        t.crouch_height = SDL_min(t.crouch_height, t.height);
        t.eye_height = SDL_min(t.eye_height, SDL_max(t.height - t.eye_near, 0.5f * t.height));
        t.crouch_eye_height = SDL_min(t.crouch_eye_height, SDL_max(t.crouch_height - t.eye_near, 0.5f * t.crouch_height));
    }
    return t;
}

Nav3d *walker3_nav(const Walker3World *w, int kind)
{
    if (w == NULL) return NULL;
    Nav3d *own = w->kind_nav[SDL_clamp(kind, 0, WALKERS3_KINDS - 1)];
    return own != NULL ? own : w->nav;
}

void walkers3_bound(const Walkers3 *ws, const Walker3World *w, int kind, float *rise, float *radius)
{
    PmoveTuning fallback;
    const Walker3Config *cfg = &ws->kinds[SDL_clamp(kind, 0, WALKERS3_KINDS - 1)];
    const PmoveTuning t = walker3_body_tuning(cfg, walker3_world_tuning(w, &fallback));
    const Vec3 h = pmove3_half(&t, false);
    /* Across: the farthest a corner of the box walkers3_box gives gets from
     * the feet's line, whatever the yaw. A standing body's box does not turn:
     * its half diagonal. A kind's own box turns, and the answer is the
     * axis-aligned box ROUND the turned one, half sizes |cos| hx + |sin| hz
     * and |sin| hx + |cos| hz: its corner is at most hx + hz from its middle
     * (at 45 degrees), and the middle is the offset's length from the feet. */
    float across = SDL_sqrtf(h.x * h.x + h.z * h.z);
    if (cfg->box_half_x > 0.0f || cfg->box_half_z > 0.0f) {
        const float hx = cfg->box_half_x > 0.0f ? cfg->box_half_x : h.x, hz = cfg->box_half_z > 0.0f ? cfg->box_half_z : h.z;
        across = SDL_sqrtf(cfg->box_offset_x * cfg->box_offset_x + cfg->box_offset_z * cfg->box_offset_z) + hx + hz;
    }
    const float half_height = 0.5f * (cfg->box_height > 0.0f ? cfg->box_height : 2.0f * h.y);
    *rise = half_height;
    *radius = SDL_sqrtf(across * across + half_height * half_height);
}

void walkers3_box(const Walkers3 *ws, const Walker3World *w, int i, Vec3 *lo, Vec3 *hi)
{
    if (i < 0 || i >= WALKERS3_MAX) {   /* no such walker: an empty box at the origin */
        *lo = *hi = vec3(0.0f, 0.0f, 0.0f);
        return;
    }
    PmoveTuning fallback;
    const Walker3 *m = &ws->items[i];
    const Walker3Config *cfg = walker3_kind_config(ws, m);
    const PmoveTuning t = walker3_body_tuning(cfg, walker3_world_tuning(w, &fallback));
    const Vec3 c = pmove3_centre(&t, m->body.pos, false), h = pmove3_half(&t, false);
    *lo = vec3_sub(c, h);
    *hi = vec3_add(c, h);
    /* Its kind's own size, where the config gives one: about the same middle, up from the same feet. */
    if (cfg->box_half_x > 0.0f || cfg->box_half_z > 0.0f) {
        const float hx = cfg->box_half_x > 0.0f ? cfg->box_half_x : h.x, hz = cfg->box_half_z > 0.0f ? cfg->box_half_z : h.z;
        /* The box is in the walker's frame; the answer is the axis-aligned box round it once turned. */
        const float s = SDL_sinf(m->body.yaw), co = SDL_cosf(m->body.yaw);
        const Vec3 mid = vec3(c.x + cfg->box_offset_x * co + cfg->box_offset_z * s, c.y, c.z - cfg->box_offset_x * s + cfg->box_offset_z * co);
        const float wx = SDL_fabsf(co) * hx + SDL_fabsf(s) * hz, wz = SDL_fabsf(s) * hx + SDL_fabsf(co) * hz;
        lo->x = mid.x - wx; hi->x = mid.x + wx;
        lo->z = mid.z - wz; hi->z = mid.z + wz;
    }
    if (cfg->box_height > 0.0f) hi->y = lo->y + cfg->box_height;
}

void walkers3_hold(Walkers3 *ws, int i, bool held)
{
    if (i < 0 || i >= WALKERS3_MAX || !ws->items[i].active) return;
    ws->items[i].held = held;
}

void walkers3_shift(Walkers3 *ws, Vec3 by)
{
    if (ws == NULL) return;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        Walker3 *m = &ws->items[i];
        if (!m->active) continue;
        pmove3_shift(&m->body, by);
        m->aim = vec3_sub(m->aim, by);
        m->home = vec3_sub(m->home, by);
        m->wander_to = vec3_sub(m->wander_to, by);
        m->headway_at = vec3_sub(m->headway_at, by);
    }
    for (int e = 0; e < ws->event_count && e < WALKERS3_EVENTS; e++) {
        Walker3Event *ev = &ws->events[e];
        ev->pos = vec3_sub(ev->pos, by);
        if (ev->kind == WALKER3_EV_FIRE) ev->muzzle = vec3_sub(ev->muzzle, by);   /* 'aim' is a direction: unchanged */
    }
}

void walkers3_wake(Walkers3 *ws, int i)
{
    if (i < 0 || i >= WALKERS3_MAX) return;
    Walker3 *m = &ws->items[i];
    if (!walker3_alive(m)) return;
    m->held = false;
    m->unseen = 0.0f;
    m->goal = -1;        /* its way is asked afresh */
    m->path_clock = 0.0f;
    if (m->state != WALKER3_HURT) walker3_set_state(ws, i, WALKER3_CHASE, WALKER3_WHY_WOKEN, 0.0f, 0.0f, 0.0f);
}

/* ---- The separation ------------------------------------------------------- */

/* Moves a body of tuning 't' sideways by 'push', as far as it goes before a wall. */
static void shove(PmoveBody *b, const Walker3World *w, const PmoveTuning *t, Vec3 push)
{
    Vec3 c = pmove3_centre(t, b->pos, b->crouched);
    const Vec3 h = pmove3_half(t, b->crouched);
    Trace3 tr;
    w->move.trace(w->move.user, c, vec3_add(c, push), h, &tr);
    if (tr.all_solid) {   /* resting exactly on the floor counts as in it: a hair above */
        c.y += 2.0f * BRUSH3_TRACE_EPSILON;
        w->move.trace(w->move.user, c, vec3_add(c, push), h, &tr);
    }
    if (!tr.all_solid && tr.fraction > 0.0f) b->pos = vec3_sub(tr.end, vec3(0.0f, h.y, 0.0f));
}

/* Pushes bodies 'a' (tuning 'ta') and 'b' (tuning 'tb') apart if their boxes overlap, each by half the overlap. */
static void push_apart(PmoveBody *a, const PmoveTuning *ta, PmoveBody *b, const PmoveTuning *tb, const Walker3World *w, float tie)
{
    const Vec3 ha = pmove3_half(ta, a->crouched), hb = pmove3_half(tb, b->crouched);
    if (a->pos.y >= b->pos.y + hb.y * 2.0f || b->pos.y >= a->pos.y + ha.y * 2.0f) return;   /* one above the other */
    const float dx = b->pos.x - a->pos.x, dz = b->pos.z - a->pos.z;
    const float ox = ha.x + hb.x - SDL_fabsf(dx), oz = ha.z + hb.z - SDL_fabsf(dz);
    if (ox <= 0.0f || oz <= 0.0f) return;
    Vec3 push;
    if (ox <= oz) {
        push = vec3((dx > 0.0f ? 1.0f : dx < 0.0f ? -1.0f : tie) * (ox * 0.5f + BRUSH3_TRACE_EPSILON), 0.0f, 0.0f);
    } else {
        push = vec3(0.0f, 0.0f, (dz > 0.0f ? 1.0f : dz < 0.0f ? -1.0f : tie) * (oz * 0.5f + BRUSH3_TRACE_EPSILON));
    }
    shove(a, w, ta, vec3_scale(push, -1.0f));
    shove(b, w, tb, push);
}

void walkers3_separate(Walkers3 *ws, const Walker3World *w, PmoveBody *other)
{
    if (w == NULL || w->move.trace == NULL) return;
    PmoveTuning fallback;
    const PmoveTuning *t = walker3_world_tuning(w, &fallback);
    PmoveTuning bodies[WALKERS3_KINDS];   /* each kind's body, made once (a few hundred bytes on the stack) */
    for (int k = 0; k < WALKERS3_KINDS; k++) bodies[k] = walker3_body_tuning(&ws->kinds[k], t);
    Vec3 before[WALKERS3_MAX];   /* where each stood: a push is ground its feet moved too (the walk cycle) */
    int  alive[WALKERS3_MAX];    /* the living free walkers' indices, lowest first: the pairs below skip the rest */
    int  count = 0;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        before[i] = ws->items[i].body.pos;
        if (walker3_alive(&ws->items[i]) && !ws->items[i].held) alive[count++] = i;
    }
    /* Every pair of the living, in the pool's order (the order the pushes are made in is part of
     * the result, so a replay gives the same game). n living walkers make n(n-1)/2 pairs: 32640 at
     * 256, each a few comparisons until two boxes really overlap, when the traces are made. */
    for (int a = 0; a < count; a++) {
        Walker3 *ma = &ws->items[alive[a]];
        const PmoveTuning *ta = &bodies[SDL_clamp(ma->kind, 0, WALKERS3_KINDS - 1)];
        for (int b = a + 1; b < count; b++) {
            Walker3 *mb = &ws->items[alive[b]];
            push_apart(&ma->body, ta, &mb->body, &bodies[SDL_clamp(mb->kind, 0, WALKERS3_KINDS - 1)], w, 1.0f);
        }
        if (other != NULL) push_apart(&ma->body, ta, other, t, w, -1.0f);
    }
    for (int i = 0; i < WALKERS3_MAX; i++) walker3_walk_by(&ws->items[i], walker3_kind_config(ws, &ws->items[i]), before[i]);
}
