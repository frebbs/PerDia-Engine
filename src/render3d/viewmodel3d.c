/* =============================================================================
 * render3d/viewmodel3d.c: a first-person weapon's frame (see viewmodel3d.h)
 *
 * The frame starts as the eye's own axes at the weapon's place, then each
 * motion moves or turns it a little, in the eye's coordinates: the sway
 * AGAINST the turn (the weapon is late), the bob with the walk's phase,
 * the kick straight back and nose up, the lowering down and nose down, the
 * roll into a sidestep. All arithmetic; no state.
 * ============================================================================= */
#include "render3d/viewmodel3d.h"

#include <SDL3/SDL.h>

ViewModel3 viewmodel3_default(void)
{
    return (ViewModel3){ .right = 0.2f, .down = 0.2f, .forward = 0.45f, .scale = 1.0f, .sway = 0.012f, .sway_max = 0.03f,
                         .sway_turn = 0.02f, .bob_up = 0.012f, .bob_side = 0.008f, .kick_back = 0.07f, .kick_up = 0.12f,
                         .lower_drop = 0.35f, .lower_pitch = 0.7f, .roll = 0.06f };
}

float viewmodel3_kick(float shot_age, float kick_time)
{
    if (kick_time <= 0.0f || shot_age < 0.0f || shot_age >= kick_time) return 0.0f;
    const float left = 1.0f - shot_age / kick_time;
    return left * left;
}

Frame3 viewmodel3_frame(const ViewModel3 *v, const ViewModel3State *s, Vec3 eye, const Basis3 *view)
{
    const float kick = SDL_clamp(s->kick, 0.0f, 1.0f), lowered = 1.0f - SDL_clamp(s->raised, 0.0f, 1.0f);
    const float stride = SDL_clamp(s->stride, 0.0f, 1.0f);
    /* Late behind a turn: turning right leaves it to the left, looking down leaves it up. */
    const float lag_x = SDL_clamp(-s->turn_yaw * v->sway, -v->sway_max, v->sway_max);
    const float lag_y = SDL_clamp(s->turn_pitch * v->sway, -v->sway_max, v->sway_max);
    /* The bob: down twice a cycle (once a step), from side to side once. */
    const float bob_y = -v->bob_up * SDL_fabsf(SDL_sinf(s->walk_phase)) * stride;
    const float bob_x = v->bob_side * SDL_cosf(s->walk_phase) * stride;
    const float x = v->right + lag_x + bob_x;
    const float y = -v->down + lag_y + bob_y - v->lower_drop * lowered;
    const float z = v->forward - v->kick_back * kick;
    Frame3 f = frame3_axes(vec3_add(eye, vec3_add(vec3_scale(view->right, x), vec3_add(vec3_scale(view->up, y), vec3_scale(view->forward, z)))),
                           view->right, view->up, view->forward);
    /* The turns, about its own axes: nose up with the kick (a negative pitch), down as it is lowered; a
     * little back against the turn; a roll into the sidestep. */
    f = frame3_turn(f, -v->kick_up * kick + v->lower_pitch * lowered + SDL_clamp(s->turn_pitch, -3.0f, 3.0f) * -v->sway_turn,
                    SDL_clamp(s->turn_yaw, -3.0f, 3.0f) * -v->sway_turn, SDL_clamp(s->strafe, -1.0f, 1.0f) * v->roll);
    return frame3_scaled(f, v->scale > 0.0f ? v->scale : 1.0f);
}

Vec3 viewmodel3_point(const Frame3 *frame, Vec3 local)
{
    return frame3_point(frame, local);
}
