/* =============================================================================
 * physics/aim3d.c: hitting a moving target with a falling shot (see aim3d.h)
 *
 * The solution: a shot fired at velocity V (its own part, along the unit
 * direction at speed S, plus the shooter's C) is at from + V t - (0, g t^2/2, 0)
 * after t seconds; the target is at P + W t. Setting them equal gives
 *     V = (P + W t - from) / t + (0, g t / 2, 0)
 * and the shot's own part, V - C, must have length S. Starting from the
 * straight-line time, a few rounds of "how long, then how fast would it need
 * to go" settle t.
 * ============================================================================= */

#include "physics/aim3d.h"

#include <SDL3/SDL.h>

bool aim3_solution(Vec3 from, Vec3 carry, Vec3 target, Vec3 target_vel, Aim3Shot shot, Vec3 *dir)
{
    const float speed = SDL_max(shot.speed, 1.0f), life = SDL_max(shot.life, 0.01f);
    float t = SDL_max(vec3_length(vec3_sub(target, from)) / speed, 0.01f);
    Vec3 own = vec3(0.0f, 0.0f, 0.0f);
    for (int round = 0; round < 8; round++) {
        const Vec3 meet = vec3_add(target, vec3_scale(target_vel, t));
        const Vec3 v = vec3_add(vec3_scale(vec3_sub(meet, from), 1.0f / t), vec3(0.0f, 0.5f * shot.gravity * t, 0.0f));
        own = vec3_sub(v, carry);
        t = SDL_clamp(t * vec3_length(own) / speed, 0.01f, life);   /* too fast: give it longer; too slow: less */
    }
    if (t >= life) return false;
    if (SDL_fabsf(vec3_length(own) - speed) > speed * 0.1f) return false;   /* the speed must come out right (within a tenth) */
    *dir = vec3_normalise(own, vec3(0.0f, 0.0f, 1.0f));
    return true;
}

void aim3_lock_clear(Aim3Lock *lock)
{
    SDL_memset(lock, 0, sizeof *lock);
    lock->target = -1;
}

void aim3_lock_update(Aim3Lock *lock, const Aim3Candidate *candidates, int count, Vec3 from, Vec3 carry, Vec3 gun,
                      float cone, float range, float need, Aim3Shot shot, float dt)
{
    /* The candidate nearest the guns' line, inside the cone and the range. */
    int best = -1;
    float best_angle = cone;
    for (int i = 0; i < count && cone > 0.0f; i++) {
        if (!candidates[i].active) continue;
        const Vec3 to = vec3_sub(candidates[i].pos, from);
        const float d = vec3_length(to);
        if (d > range || d < 1.0f) continue;
        const float angle = SDL_acosf(SDL_clamp(vec3_dot(vec3_scale(to, 1.0f / d), gun), -1.0f, 1.0f));
        if (angle >= best_angle) continue;
        best = i;
        best_angle = angle;
    }
    if (best != lock->target) {   /* a new target (or none): the lock starts again */
        lock->target = best;
        lock->held = 0.0f;
    } else if (best >= 0) {
        lock->held += dt;
    }
    lock->locked = best >= 0 && lock->held >= need;
    lock->at = best >= 0 ? candidates[best].pos : vec3(0.0f, 0.0f, 0.0f);
    lock->solved = best >= 0 && aim3_solution(from, carry, candidates[best].pos, candidates[best].vel, shot, &lock->aim);
}

Vec3 aim3_fire_direction(const Aim3Lock *lock, Vec3 gun, float assist)
{
    if (!lock->locked || !lock->solved || assist <= 0.0f) return gun;
    const float angle = SDL_acosf(SDL_clamp(vec3_dot(lock->aim, gun), -1.0f, 1.0f));
    return angle <= assist ? lock->aim : gun;
}

Aim3Shot aim3_shot_default(void)
{
    return (Aim3Shot){ .speed = 900.0f, .gravity = 0.0f, .life = 2.2f };
}
