/* =============================================================================
 * systems/switches3d.c: switches a player uses (see systems/switches3d.h)
 *
 * A use is a line against each switch's box: the plate's half size turned by
 * its yaw into a box upright in the world (the box round the turned plate),
 * grown by the grace. The nearest box the line meets wins.
 * ============================================================================= */
#include "systems/switches3d.h"

#include <SDL3/SDL.h>
#include "physics/collide3d.h"   /* Ray3, Aabb3, ray3_aabb */

Switches3Config switches3_config_default(void)
{
    return (Switches3Config){ .reach = 1.8f, .grace = 0.15f, .lever_speed = 5.0f, .button_reset = 1.0f };
}

void switches3_init(Switches3 *ss, const Switches3Config *cfg)
{
    SDL_memset(ss, 0, sizeof *ss);   /* sizeof *ss: the whole pool, not the pointer */
    ss->cfg = cfg != NULL ? *cfg : switches3_config_default();
}

int switches3_add(Switches3 *ss, Vec3 pos, float yaw, Switch3Kind kind)
{
    if (ss->count >= SWITCHES3_MAX) {
        ss->dropped++;
        return -1;
    }
    ss->items[ss->count] = (Switch3){ .active = true, .pos = pos, .yaw = yaw, .size = vec3(0.15f, 0.22f, 0.06f),
                                      .kind = kind, .reset = ss->cfg.button_reset };
    return ss->count++;
}

static void emit(Switches3 *ss, Switch3EventKind kind, int k, int body)
{
    if (ss->event_count >= SWITCHES3_EVENTS) {
        ss->dropped++;
        return;
    }
    ss->events[ss->event_count++] = (Switch3Event){ kind, k, body, ss->items[k].pos };
}

void switches3_tick(Switches3 *ss, float dt)
{
    ss->event_count = 0;
    for (int k = 0; k < ss->count; k++) {
        Switch3 *s = &ss->items[k];
        if (!s->active) continue;
        if (s->kind == SWITCH3_BUTTON && s->on) {
            s->timer -= dt;
            if (s->timer <= 0.0f) {
                s->on = false;
                emit(ss, SWITCH3_EV_OFF, k, -1);
            }
        }
        s->prev_lever = s->lever;
        const float want = s->on ? 1.0f : 0.0f, step = ss->cfg.lever_speed * dt;
        s->lever = s->lever < want ? SDL_min(want, s->lever + step) : SDL_max(want, s->lever - step);
    }
}

/* The box round switch 's''s plate turned by its yaw, grown by 'grace'. */
static Aabb3 switch_box(const Switch3 *s, float grace)
{
    const float c = SDL_fabsf(SDL_cosf(s->yaw)), n = SDL_fabsf(SDL_sinf(s->yaw));
    /* The plate's own x runs across its face and z out of it; turned by the
     * yaw, each world axis takes a share of both. */
    const Vec3 h = vec3(c * s->size.x + n * s->size.z + grace, s->size.y + grace, n * s->size.x + c * s->size.z + grace);
    return (Aabb3){ vec3_sub(s->pos, h), vec3_add(s->pos, h) };
}

int switches3_aimed(const Switches3 *ss, Vec3 eye, Vec3 dir, float reach)
{
    const Vec3 d = vec3_normalise(dir, vec3(0, 0, 0));
    if (vec3_dot(d, d) <= 0.0f) return -1;
    float best_t = SDL_min(reach, ss->cfg.reach);
    int best = -1;
    for (int k = 0; k < ss->count; k++) {
        const Switch3 *s = &ss->items[k];
        Hit3 hit;
        if (!s->active || !ray3_aabb((Ray3){ eye, d }, switch_box(s, ss->cfg.grace), &hit)) continue;
        if (hit.t >= 0.0f && hit.t <= best_t) {   /* '<=': the first of two at one distance stays */
            best_t = hit.t;
            best = k;
        }
    }
    return best;
}

int switches3_use(Switches3 *ss, Vec3 eye, Vec3 dir, float reach, int body)
{
    const int k = switches3_aimed(ss, eye, dir, reach);
    if (k < 0) return -1;
    Switch3 *s = &ss->items[k];
    if (s->locked) {
        emit(ss, SWITCH3_EV_REFUSED, k, body);
        return k;
    }
    if (s->kind == SWITCH3_BUTTON && s->on) return k;   /* pressed again while still in: nothing more */
    s->on = !s->on;
    s->timer = s->reset;
    s->uses++;
    emit(ss, s->on ? SWITCH3_EV_ON : SWITCH3_EV_OFF, k, body);
    return k;
}

void switches3_set(Switches3 *ss, int k, bool on)
{
    if (k < 0 || k >= ss->count) return;
    ss->items[k].on = on;
    ss->items[k].timer = ss->items[k].reset;
}

void switches3_lock(Switches3 *ss, int k, bool locked)
{
    if (k >= 0 && k < ss->count) ss->items[k].locked = locked;
}

float switches3_lever(const Switches3 *ss, int k, float alpha)
{
    if (k < 0 || k >= ss->count) return 0.0f;
    const Switch3 *s = &ss->items[k];
    const float t = s->prev_lever + (s->lever - s->prev_lever) * SDL_clamp(alpha, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);   /* eased: smoothstep */
}
