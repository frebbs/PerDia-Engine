/* =============================================================================
 * systems/walker3d_leap.c: a walker's POUNCE (see systems/walker3d.h, LEAP)
 *
 * A kind with a leap (Walker3Config.leap_max above 0) that is chasing may
 * crouch and spring at the target. The pounce is one state, WALKER3_LEAP,
 * in three parts (Walker3.leap_phase): CROUCH, AIR, LAND. Its clock
 * (Walker3.state_time) starts again at 0 with each part.
 *
 * THE ARC: the spring's upward speed vy = sqrt(2 g h) puts the top of the
 * arc h = leap_height above its start (g the body's gravity). The time it
 * takes to come down to the target's height dy above the start is the later
 * root of dy = vy t - g t^2 / 2:
 *     t = (vy + sqrt(vy^2 - 2 g dy)) / g,
 * and the flat speed that brings it to the target's feet in that time is
 * d / t (capped at leap_speed). A target higher than the arc's top
 * (vy^2 < 2 g dy) cannot be leapt at. The flight itself is not scripted:
 * the body is given that velocity and the tick's pmove3_tick moves it with
 * no keys, under gravity, sliding along what it meets. So a leap that meets
 * a wall stops at it and drops, as any body would.
 *
 * DETERMINISTIC: the only randomness, the cooldown's jitter, comes from the
 * walker's own stream, drawn only by a kind that leaps (a kind with no leap
 * draws nothing here, so its stream, and a replay of it, is as before).
 * ============================================================================= */
#include "systems/walker3d_internal.h"

#include <SDL3/SDL.h>

/* A landing counts only after this long in the air (the first tick still
 * stands on the ground it leaves from), seconds. */
static const float AIRBORNE = 0.05f;

/* The wait before it may leap again: the cooldown, varied by the jitter
 * (1 plus or minus up to leap_jitter times). */
static float next_wait(Walker3 *m, const Walker3Config *c)
{
    const float jitter = SDL_clamp(c->leap_jitter, 0.0f, 1.0f);
    return SDL_max(0.0f, c->leap_cooldown * (1.0f + jitter * rng_float_range(&m->rng, -1.0f, 1.0f)));
}

bool walker3_leap_begin(Walkers3 *ws, int i, Vec3 target)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = walker3_kind_config(ws, m);
    if (c->leap_max <= 0.0f || !m->sees || !m->body.on_ground || m->leap_clock > 0.0f) return false;
    const float d = walker3_flat_distance(m->body.pos, target);
    if (d < c->leap_min || d > c->leap_max || target.y - m->body.pos.y > c->leap_rise) return false;
    walker3_set_state(ws, i, WALKER3_LEAP, WALKER3_WHY_LEAP_BAND, d, c->leap_min, c->leap_max);
    m->leap_phase = WALKER3_LEAP_CROUCH;
    m->struck = false;
    walker3_emit(ws, WALKER3_EV_CROUCH, i, 0);
    return true;
}

/* Gives 'm' the velocity of an arc to 'target' (see the file's comment).
 * False if no arc reaches it (no gravity, too high, or straight above). */
static bool spring(Walker3 *m, const Walker3Config *c, Vec3 target, float g)
{
    const float d = walker3_flat_distance(m->body.pos, target), dy = target.y - m->body.pos.y;
    const float vy = SDL_sqrtf(2.0f * g * SDL_max(c->leap_height, 0.0f));
    const float under = vy * vy - 2.0f * g * dy;
    if (g <= 0.0f || under < 0.0f || d < 0.01f) return false;
    const float t = (vy + SDL_sqrtf(under)) / g;
    if (t <= 0.0f) return false;
    float across = d / t;
    if (c->leap_speed > 0.0f) across = SDL_min(across, c->leap_speed);
    const Vec3 way = vec3((target.x - m->body.pos.x) / d, 0.0f, (target.z - m->body.pos.z) / d);
    m->body.yaw = SDL_atan2f(way.x, way.z);   /* yaw 0 faces +z */
    m->body.vel = vec3(way.x * across, vy, way.z * across);
    m->body.on_ground = false;
    /* A box resting exactly on the floor counts as in it (its first trace is all solid, and the fall's speed is
     * taken away): it leaves from a hair above, as the separation's shove does. */
    m->body.pos.y += 2.0f * BRUSH3_TRACE_EPSILON;
    return true;
}

/* True if the jaws of 'm' reach a target with its feet at 'target': near
 * enough (flat), its feet between leap_below under and leap_above over the
 * target's, and seeing it (its body stops short of a wall: the jaws must not
 * reach through one). */
static bool bite_reaches(const Walker3 *m, const Walker3Config *c, Vec3 target)
{
    const float dy = m->body.pos.y - target.y;
    return m->sees && walker3_flat_distance(m->body.pos, target) <= c->leap_reach && dy >= -c->leap_below &&
           dy <= c->leap_above;
}

/* Back to the chase (the leap's end, or a crouch that did not spring). */
static void chase_on(Walkers3 *ws, int i, Walker3Why why)
{
    Walker3 *m = &ws->items[i];
    walker3_set_state(ws, i, WALKER3_CHASE, why, 0.0f, 0.0f, 0.0f);
    m->unseen = 0.0f;
    m->goal = -1;
}

void walker3_leap_think(Walkers3 *ws, int i, Vec3 target, bool alive, float g, float dt)
{
    Walker3 *m = &ws->items[i];
    const Walker3Config *c = walker3_kind_config(ws, m);
    switch ((Walker3LeapPhase)m->leap_phase) {
    case WALKER3_LEAP_CROUCH:
        walker3_turn_towards(m, c, walker3_yaw_to(m->body.pos, target), dt);   /* it faces its prey */
        if (m->state_time < c->leap_crouch) break;
        if (alive && m->sees && m->body.on_ground && spring(m, c, target, g)) {
            m->leap_phase = WALKER3_LEAP_AIR;
            m->state_time = 0.0f;
            m->struck = false;
            walker3_emit(ws, WALKER3_EV_LEAP, i, 0);
        } else {   /* the prey gone behind cover or out of the arc's reach: it runs instead, and waits to try again */
            m->leap_clock = next_wait(m, c);
            chase_on(ws, i, WALKER3_WHY_NO_SPRING);
        }
        break;
    case WALKER3_LEAP_AIR: {
        if (!m->struck && alive && bite_reaches(m, c, target)) {
            m->struck = true;
            walker3_emit(ws, WALKER3_EV_BITE, i, c->leap_damage);
            m->body.vel.x = m->body.vel.z = 0.0f;   /* it has struck: it drops where it is */
        }
        const bool landed = m->body.on_ground && m->state_time >= AIRBORNE;
        if (!landed && (c->leap_time <= 0.0f || m->state_time < c->leap_time)) break;
        m->leap_phase = WALKER3_LEAP_LAND;
        m->state_time = 0.0f;
        m->leap_clock = next_wait(m, c);
        walker3_emit(ws, WALKER3_EV_LAND, i, 0);
        break;
    }
    case WALKER3_LEAP_LAND:
    default:
        if (m->state_time >= c->leap_recover) chase_on(ws, i, WALKER3_WHY_LANDED);
        break;
    }
}
