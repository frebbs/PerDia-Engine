/* =============================================================================
 * game/demo_bot.c: the scripted player (see demo_bot.h)
 *
 * It walks the level's route (Level.route) from the spawn to the alcove's
 * key, then back and through the red door to the exit; it turns with the
 * mouse's motion towards where it goes, and it fights: the nearest walker it can
 * see within range is turned to and shot; a hazard barrel with a walker by
 * it is shot instead (the blast does the work). It keeps no state of its
 * own: where it is on the route comes from where it stands and whether it
 * holds the key, so the same World always gets the same input.
 * ============================================================================= */
#include "game/demo_bot.h"

#include <SDL3/SDL.h>
#include "core/math.h"
#include "core/tuning.h"

static const float FIGHT_RANGE = 14.0f, AIM_OK = 0.05f, TURN_STEP = 0.1f, ARRIVED = 1.6f;

static float flat_dist(Vec3 a, Vec3 b)
{
    return SDL_sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
}

/* How far 'p' is from the segment a..b, seen from above. */
static float segment_dist(Vec3 p, Vec3 a, Vec3 b)
{
    const float dx = b.x - a.x, dz = b.z - a.z, len2 = dx * dx + dz * dz;
    const float t = len2 > 0.0f ? SDL_clamp(((p.x - a.x) * dx + (p.z - a.z) * dz) / len2, 0.0f, 1.0f) : 0.0f;
    return flat_dist(p, vec3(a.x + dx * t, 0.0f, a.z + dz * t));
}

/* The route's next point: the end of the leg it is nearest, in this stretch
 * (to the key, or from it), or the one after when it has come to that end. */
static Vec3 next_point(const World *w)
{
    const Level *l = &w->level;
    const Vec3 p = w->player.body.pos;
    const bool keyed = keys3_has(w->player.keys, LEVEL_RED_KEY);
    const int key_at = 5, first = keyed ? key_at : 0, last = keyed ? l->route_count - 1 : key_at;
    int leg = first;
    float best = 1e30f;
    for (int i = first; i < last && i + 1 < l->route_count; i++) {
        const float d = segment_dist(p, l->route[i], l->route[i + 1]);
        if (d < best - 0.01f) {
            best = d;
            leg = i;
        }
    }
    int aim = SDL_min(leg + 1, last);
    if (flat_dist(p, l->route[aim]) < ARRIVED) aim = SDL_min(aim + 1, last);
    return l->route[SDL_clamp(aim, 0, l->route_count - 1)];
}

/* Something to shoot: its chest's place in *at. False: nothing in sight. */
static bool pick_target(const World *w, Vec3 eye, Vec3 *at)
{
    float best = FIGHT_RANGE;
    bool found = false;
    for (int i = 0; i < WALKERS3_MAX; i++) {
        const Walker3 *m = &w->walkers.items[i];
        if (!walker3_alive(m)) continue;
        const Vec3 chest = vec3_add(m->body.pos, vec3(0, m->kind == 1 ? 0.5f : 1.2f, 0));
        const float d = vec3_length(vec3_sub(chest, eye));
        if (d >= best || !world_open_line(w, eye, chest)) continue;
        best = d;
        *at = chest;
        found = true;
        /* A hazard barrel close by it, and far enough from the bot: the barrel instead. */
        for (int b = 0; b < w->hazards.count; b++) {
            const Barrel3 *br = &w->hazards.barrels[b];
            const Vec3 c = hazards3_centre(&w->hazards, b);
            if (!br->active || br->kind != 1 || flat_dist(br->pos, m->body.pos) > 3.0f || flat_dist(br->pos, eye) < 6.5f) continue;
            if (world_open_line(w, eye, c)) *at = c;
        }
    }
    return found;
}

void demo_bot_input(const World *w, int player, Input *in, Uint64 tick)
{
    (void)player;   /* one player */
    for (int a = 0; a < ACTION_COUNT; a++) {
        in->was_down[a] = in->down[a];
        in->down[a] = false;
    }
    in->mouse_dx = in->mouse_dy = 0.0f;
    for (int a = 0; a <= AXIS_COUNT; a++) in->axis[a] = 0.0f;
    if (w->phase == PHASE_GAME_OVER) {
        in->down[ACTION_FIRE] = (tick % 30) == 0;
    } else if (w->player.alive && w->phase == PHASE_PLAYING) {
        const PmoveBody *b = &w->player.body;
        const Vec3 eye = vec3_add(b->pos, vec3(0, b->eye, 0));
        Vec3 target;
        const bool fight = pick_target(w, eye, &target);
        const Vec3 goal = fight ? target : next_point(w);
        const float want_yaw = SDL_atan2f(goal.x - eye.x, goal.z - eye.z);
        const float err = angle_delta(b->yaw, want_yaw);
        const float want_pitch = fight ? -SDL_atan2f(target.y - eye.y, flat_dist(target, eye)) : 0.0f;
        /* It turns as a mouse would: up to TURN_STEP radians a tick, towards where it wants to look. */
        in->mouse_dx = clampf(err, -TURN_STEP, TURN_STEP) / SDL_max(tune.mouse_turn, 1e-5f);
        in->mouse_dy = clampf(want_pitch - b->pitch, -TURN_STEP, TURN_STEP) / SDL_max(tune.mouse_turn, 1e-5f);
        const bool close_fight = fight && flat_dist(target, eye) < 5.0f;
        if (!close_fight && SDL_fabsf(err) < 0.7f) in->axis[AXIS_MOVE_Y] = -1.0f;   /* forward */
        if (close_fight) in->axis[AXIS_MOVE_Y] = 0.6f;                              /* back off a little */
        in->down[ACTION_FIRE] = fight && SDL_fabsf(err) < AIM_OK && SDL_fabsf(want_pitch - b->pitch) < 0.12f;
        /* Hardly moving while it wants to: a hop, now and then, gets it over a lip or round a body. */
        if (in->axis[AXIS_MOVE_Y] < 0.0f && pmove3_ground_speed(b) < 0.5f && (tick % 90) < 3) in->down[ACTION_JUMP] = true;
    }
    in->move_x = in->axis[AXIS_MOVE_X];
    in->move_y = in->axis[AXIS_MOVE_Y];
    for (int a = 0; a < ACTION_COUNT; a++) in->pressed[a] = in->down[a] && !in->was_down[a];
}
