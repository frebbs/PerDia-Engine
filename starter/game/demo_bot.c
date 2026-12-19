/* =============================================================================
 * game/demo_bot.c: the scripted player (see demo_bot.h)
 *
 * It walks a circle round the room's middle: each tick it finds where it
 * stands on the circle and aims a little further round it. The pillar and
 * the crates are inside the circle, the walls outside it. Where it is
 * comes from the World, so the bot keeps no state. A game's own bot plays
 * its own rules (halls/game/demo_bot.c in the engine's folder).
 * ============================================================================= */

#include "game/demo_bot.h"

#include <SDL3/SDL.h>
#include "core/tuning.h"

static const float RADIUS = 6.0f, AHEAD = 0.4f, TURN_STEP = 0.1f;   /* metres; radians round the circle; radians per tick */

void demo_bot_input(const World *w, int player, Input *in, Uint64 tick)
{
    (void)player;   /* one player */
    for (int a = 0; a < ACTION_COUNT; a++) {
        in->was_down[a] = in->down[a];
        in->down[a] = false;
    }
    in->mouse_dx = in->mouse_dy = 0.0f;
    for (int a = 0; a <= AXIS_COUNT; a++) in->axis[a] = 0.0f;
    const PmoveBody *b = &w->player.body;
    /* The point a little ahead of us on the circle, and the way to turn to face it. */
    const float here = SDL_atan2f(b->pos.x, b->pos.z);
    const Vec3 goal = vec3(RADIUS * SDL_sinf(here + AHEAD), 0.0f, RADIUS * SDL_cosf(here + AHEAD));
    const float want_yaw = SDL_atan2f(goal.x - b->pos.x, goal.z - b->pos.z);
    const float err = angle_delta(b->yaw, want_yaw);
    in->mouse_dx = clampf(err, -TURN_STEP, TURN_STEP) / SDL_max(tune.mouse_turn, 1e-5f);   /* as a mouse would turn it */
    if (SDL_fabsf(err) < 0.7f) in->axis[AXIS_MOVE_Y] = -1.0f;   /* forward */
    if ((tick % 150) < 3) in->down[ACTION_JUMP] = true;          /* a hop now and then */
    in->move_x = in->axis[AXIS_MOVE_X];
    in->move_y = in->axis[AXIS_MOVE_Y];
    for (int a = 0; a < ACTION_COUNT; a++) in->pressed[a] = in->down[a] && !in->was_down[a];
}
