/* =============================================================================
 * systems/seeker3d.c: a first-person player that goes where it is sent
 * (see seeker3d.h)
 *
 * Each tick: the node it stands on and the goal's node; the flow field to
 * the goal (systems/nav3d.h: kept between ticks while the goal's node is
 * the same); down the flow a few steps, as far as a straight walk reaches
 * (nav3d_line): that point is where it walks. With no way to the goal it
 * goes to the node nearest it that it can reach, and waits there: what a
 * person would do at a locked door, and what the report then calls stuck.
 * ============================================================================= */

#include "systems/seeker3d.h"

#include <SDL3/SDL.h>

/* Radians the view turns at most in a tick (about 400 degrees a second, a
 * quick hand), the aim that is good enough to fire, the speed under which
 * it counts as held up (metres a second), the held-up ticks before a hop
 * and before a sidestep. Tuned by watching it in the halls. */
static const float TURN_STEP = 0.12f, AIM_YAW = 0.06f, AIM_PITCH = 0.1f, SLOW_SPEED = 0.4f;
static const float FEET_BELOW = 2.5f;   /* metres a floor may lie under the feet: a body in the air above it (a hop, a fall) stands there */
enum { HOP_AFTER = 20, SIDESTEP_AFTER = 45, SIDE_FLIP = 150, HOP_EVERY = 45 };

/* ---- The map ---------------------------------------------------------------------- */

/* Notes barrier i's answer now in the map's record. */
static void note_barrier(Seeker3Map *m, const Nav3dWorld *w, int i, bool *on, Vec3 *lo, Vec3 *hi)
{
    *lo = *hi = vec3(0.0f, 0.0f, 0.0f);
    *on = w->barrier != NULL && w->barrier(w->user, i, lo, hi);
    (void)m;
}

void seeker3_map_build(Seeker3Map *m, const Nav3dConfig *cfg, const Nav3dWorld *w)
{
    nav3d_build(&m->nav, cfg, w);
    m->built = true;
    m->barrier_count = SDL_min(w->barrier_count, SEEKER3_BARRIERS);
    for (int i = 0; i < m->barrier_count; i++) note_barrier(m, w, i, &m->on[i], &m->lo[i], &m->hi[i]);
}

/* Two boxes the same, corner for corner. */
static bool same_box(Vec3 a_lo, Vec3 a_hi, Vec3 b_lo, Vec3 b_hi)
{
    return a_lo.x == b_lo.x && a_lo.y == b_lo.y && a_lo.z == b_lo.z && a_hi.x == b_hi.x && a_hi.y == b_hi.y && a_hi.z == b_hi.z;
}

void seeker3_map_follow(Seeker3Map *m, const Nav3dWorld *w)
{
    if (!m->built) return;
    const int count = SDL_min(w->barrier_count, SEEKER3_BARRIERS);
    for (int i = 0; i < count; i++) {
        bool on;
        Vec3 lo, hi;
        note_barrier(m, w, i, &on, &lo, &hi);
        const bool was = i < m->barrier_count && m->on[i];
        if (on == was && (!on || same_box(lo, hi, m->lo[i], m->hi[i]))) continue;
        /* The world answers the new way already: relink where it was and where it is. */
        if (was) nav3d_relink_box(&m->nav, w, m->lo[i], m->hi[i]);
        if (on) nav3d_relink_box(&m->nav, w, lo, hi);
        m->on[i] = on;
        m->lo[i] = lo;
        m->hi[i] = hi;
    }
    m->barrier_count = count;
}

int seeker3_map_node(const Seeker3Map *m, Vec3 feet)
{
    const int node = nav3d_find(&m->nav, feet, FEET_BELOW);
    return node >= 0 ? node : nav3d_nearest(&m->nav, feet, 1.0f);
}

/* The node for a goal: under it, or the nearest within two metres (a key
 * lies on a crate, an exit pad's middle may be off a column's). */
static int goal_node(const Seeker3Map *m, Vec3 goal)
{
    const int node = nav3d_find(&m->nav, goal, 2.0f);
    return node >= 0 ? node : nav3d_nearest(&m->nav, goal, 2.0f);
}

float seeker3_map_walk(Seeker3Map *m, Vec3 from, Vec3 to)
{
    const int a = seeker3_map_node(m, from), b = goal_node(m, to);
    if (!m->built || a < 0 || b < 0) return NAV3D_FAR;
    nav3d_flow(&m->nav, b);
    return nav3d_walk(&m->nav, a);
}

void seeker3_map_why(Seeker3Map *m, const Nav3dWorld *w, Vec3 from, Vec3 to, char *text, size_t size)
{
    Nav3dReason r;
    const int a = seeker3_map_node(m, from);
    if (!m->built) {
        SDL_snprintf(text, size, "no walking map");
    } else if (a < 0) {
        (void)nav3d_why_stand(&m->nav, w, from, &r);
        char line[200];
        nav3d_reason_text(&r, line, sizeof line);
        SDL_snprintf(text, size, "off the walking map: %s", line);
    } else if (!nav3d_why_unreached(&m->nav, w, a, to, &r)) {
        nav3d_reason_text(&r, text, size);
    } else {
        const float walk = seeker3_map_walk(m, from, to);
        SDL_snprintf(text, size, "a way leads there (%.1f m of walk): the player did not take it", (double)walk);
    }
}

/* ---- The player ----------------------------------------------------------------------- */

void seeker3_init(Seeker3 *s)
{
    SDL_zerop(s);
    s->side = 1;
}

/* Where to walk this tick: down the flow to the goal as far as a straight
 * walk reaches; the goal itself when it stands on the goal's node or off
 * the map; its own feet when it can get no nearer. */
static Vec3 steer_point(Seeker3 *s, Seeker3Map *m, const Seeker3Sees *v)
{
    Nav3d *n = &m->nav;
    const int from = seeker3_map_node(m, v->feet);
    int to = goal_node(m, v->goal);
    s->has_way = false;
    if (!m->built || from < 0 || to < 0) return v->goal;   /* off the map: straight at it */
    nav3d_budget(n, -1);                                    /* every search to its end: no history in the answer */
    nav3d_flow(n, to);
    if (nav3d_walk(n, from) >= NAV3D_FAR) {
        to = nav3d_nearest_reachable(n, from, v->goal);    /* as near as it can get */
        if (to < 0 || to == from) return v->feet;
        nav3d_flow(n, to);
    } else {
        s->has_way = true;
    }
    if (from == to) return s->has_way ? v->goal : v->feet;
    Vec3 steer = v->goal;
    int node = from;
    for (int k = 0; k < SEEKER3_LOOKAHEAD; k++) {
        const int next = nav3d_downhill(n, node);
        if (next < 0) break;
        const Vec3 at = nav3d_pos(n, next);
        if (k > 0 && !nav3d_line(n, from, v->feet, at, next)) break;   /* the first step is always taken */
        steer = at;
        node = next;
        if (next == to) {
            if (s->has_way && nav3d_line(n, from, v->feet, v->goal, -1)) steer = v->goal;
            break;
        }
    }
    return steer;
}

/* The held-up count, and a hop or a sidestep when it has gone on too long. */
static void unstick(Seeker3 *s, const Seeker3Sees *v, bool walking, Uint64 tick, Vec3 *dir, Input *out)
{
    if (!walking || v->ground_speed >= SLOW_SPEED) {
        s->slow_ticks = 0;
        return;
    }
    s->slow_ticks++;
    if (s->slow_ticks % SIDE_FLIP == 0) s->side = -s->side;
    if (s->slow_ticks > HOP_AFTER && v->jump >= 0 && (tick % HOP_EVERY) < 3) out->down[v->jump] = true;
    if (s->slow_ticks > SIDESTEP_AFTER) {   /* a quarter turn to one side, half and half with the way */
        const Vec3 side = vec3((float)s->side * dir->z, 0.0f, -(float)s->side * dir->x);
        *dir = vec3_normalise(vec3_add(*dir, side), *dir);
    }
}

void seeker3_act(Seeker3 *s, Seeker3Map *m, const Seeker3Sees *v, Uint64 tick, Input *out)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        out->was_down[a] = out->down[a];
        out->down[a] = false;
    }
    for (int a = 0; a <= AXIS_COUNT; a++) out->axis[a] = 0.0f;
    out->mouse_dx = out->mouse_dy = out->move_x = out->move_y = 0.0f;
    if (v->active) {
        const Vec3 eye = vec3_add(v->feet, vec3(0.0f, v->eye, 0.0f));
        const Vec3 steer = v->has_goal ? steer_point(s, m, v) : v->feet;
        s->steer = steer;
        const Vec3 to_goal = vec3_sub(v->goal, v->feet), to_steer = vec3(steer.x - v->feet.x, 0.0f, steer.z - v->feet.z);
        const bool walking = v->has_goal && SDL_sqrtf(to_goal.x * to_goal.x + to_goal.z * to_goal.z) > v->arrive && vec3_length(to_steer) > 0.05f;
        Vec3 dir = vec3_normalise(to_steer, vec3(0.0f, 0.0f, 0.0f));
        float want_yaw = walking ? SDL_atan2f(dir.x, dir.z) : v->yaw, want_pitch = 0.0f;
        if (v->has_aim) {
            const float flat = SDL_sqrtf((v->aim.x - eye.x) * (v->aim.x - eye.x) + (v->aim.z - eye.z) * (v->aim.z - eye.z));
            want_yaw = SDL_atan2f(v->aim.x - eye.x, v->aim.z - eye.z);
            want_pitch = -SDL_atan2f(v->aim.y - eye.y, flat);
        }
        const float yaw_err = angle_delta(v->yaw, want_yaw), pitch_err = want_pitch - v->pitch;
        const float turn = clampf(yaw_err, -TURN_STEP, TURN_STEP), per = SDL_max(v->turn_per_mouse, 1e-6f);
        out->mouse_dx = turn / per;
        out->mouse_dy = clampf(pitch_err, -TURN_STEP, TURN_STEP) / per;
        unstick(s, v, walking, tick, &dir, out);
        if (walking) {
            /* The way, in the body's own frame after this tick's turn: forward and to the right. */
            const float yaw = v->yaw + turn;
            const float forward = dir.x * SDL_sinf(yaw) + dir.z * SDL_cosf(yaw);
            const float right = dir.x * SDL_cosf(yaw) - dir.z * SDL_sinf(yaw);
            out->move_y = -forward;   /* a stick pushed up is negative (input/input.h) */
            out->move_x = right;
        }
        if (v->has_aim && v->fire >= 0 && SDL_fabsf(yaw_err) < AIM_YAW && SDL_fabsf(pitch_err) < AIM_PITCH) out->down[v->fire] = true;
    }
    if (AXIS_COUNT > 0) out->axis[0] = out->move_x;
    if (AXIS_COUNT > 1) out->axis[1] = out->move_y;
    for (int a = 0; a < ACTION_COUNT; a++) out->pressed[a] = out->down[a] && !out->was_down[a];
}
