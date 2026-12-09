/* =============================================================================
 * render3d/vast3d.c: places in two levels, the vast-scale camera and its
 * view (see render3d/vast3d.h)
 *
 * The flight's path is in render3d/vast3d_fly.c, the layers and the scale bar
 * in render3d/vast3d_scale.c. Everything here works in doubles; only
 * vast3_view_place turns a result into floats, after the difference from
 * the eye is taken and divided by the view's unit.
 * ============================================================================= */
#include "render3d/vast3d.h"
#include "render3d/vast3d_internal.h"

#include <SDL3/SDL_stdinc.h>
#include "core/config.h"   /* GAME_WIDTH, GAME_HEIGHT: the screen the rays and projections use */

/* Where an eased zoom is taken as arrived (in the logarithm: a ten-millionth
 * of the distance), and snapped to its goal exactly. */
static const double SETTLED = 1e-7;

/* ---- Places ---------------------------------------------------------------------- */

DVec3 vast3_pos_sub(Vast3Pos a, Vast3Pos b)
{
    /* Two differences, each exact to its own rounding, then added: with one
     * anchor the first is exactly zero and the offsets keep every digit. */
    return dvec3_add(dvec3_sub(a.anchor, b.anchor), dvec3_sub(a.local, b.local));
}

DVec3 vast3_pos_world(Vast3Pos p)
{
    return dvec3_add(p.anchor, p.local);
}

Vast3Pos vast3_pos_rebase(Vast3Pos p, DVec3 anchor)
{
    return vast3_pos(anchor, dvec3_add(dvec3_sub(p.anchor, anchor), p.local));
}

Vast3Pos vast3_pos_lerp(Vast3Pos a, Vast3Pos b, double t)
{
    /* Measured from the nearer end, on that end's anchor: both ends are exact. */
    if (t < 0.5) return vast3_pos_move(a, dvec3_scale(vast3_pos_sub(b, a), t));
    return vast3_pos_move(b, dvec3_scale(vast3_pos_sub(a, b), 1.0 - t));
}

/* ---- The camera ------------------------------------------------------------------- */

void vast3_camera_init(Vast3Camera *c, Vast3Pos target, double dist, float yaw, float pitch)
{
    SDL_memset(c, 0, sizeof *c);   /* sizeof *c: the whole struct, padding too (so it compares byte for byte) */
    c->log_min = 0.0;                  /* 1 m */
    c->log_max = SDL_log(1e27);
    c->fov_x = VAST3_FOV_X;
    c->ease = 0.12f;
    c->target = c->prev_target = target;
    c->log_dist = c->prev_log_dist = c->log_goal = SDL_clamp(SDL_log(SDL_max(dist, 1e-300)), c->log_min, c->log_max);
    c->yaw = c->prev_yaw = yaw;
    c->pitch = c->prev_pitch = SDL_clamp(pitch, -VAST3_PITCH_LIMIT, VAST3_PITCH_LIMIT);
}

/* Ends a flight where it is: the zoom's goal is then the distance now. */
static void stop_flight(Vast3Camera *c)
{
    if (!c->flight.active) return;
    c->flight.active = false;
    c->log_goal = c->log_dist;
}

void vast3_camera_zoom(Vast3Camera *c, double amount)
{
    if (amount == 0.0) return;
    stop_flight(c);
    c->zooming_at = false;
    c->log_goal = SDL_clamp(c->log_goal - amount, c->log_min, c->log_max);
}

void vast3_camera_zoom_at(Vast3Camera *c, double amount, Vast3Pos point)
{
    if (amount == 0.0) return;
    vast3_camera_zoom(c, amount);
    c->zoom_at = point;
    c->zooming_at = true;
}

void vast3_camera_turn(Vast3Camera *c, float yaw, float pitch)
{
    if (yaw == 0.0f && pitch == 0.0f) return;
    stop_flight(c);
    c->yaw = angle_delta(0.0f, c->yaw + yaw);   /* kept within -pi .. pi */
    c->pitch = SDL_clamp(c->pitch + pitch, -VAST3_PITCH_LIMIT, VAST3_PITCH_LIMIT);
}

void vast3_camera_follow(Vast3Camera *c, Vast3Pos target)
{
    c->target = target;
    c->zooming_at = false;
    c->zoomed_at = false;
}

void vast3_camera_rebase(Vast3Camera *c, DVec3 anchor)
{
    c->target = vast3_pos_rebase(c->target, anchor);
    c->prev_target = vast3_pos_rebase(c->prev_target, anchor);
    c->zoom_at = vast3_pos_rebase(c->zoom_at, anchor);
}

bool vast3_camera_rebase_nearest(Vast3Camera *c, const DVec3 *anchors, int count)
{
    const double own = dvec3_length(c->target.local);   /* how far the target is from its anchor now */
    int best = -1;
    double nearest = 0.5 * own;   /* a new anchor must be less than half as far: no flapping */
    for (int i = 0; i < count; i++) {
        const double d = dvec3_length(vast3_pos_sub(c->target, vast3_pos(anchors[i], dvec3(0.0, 0.0, 0.0))));
        if (d < nearest) {
            nearest = d;
            best = i;
        }
    }
    if (best < 0) return false;
    vast3_camera_rebase(c, anchors[best]);
    return true;
}

bool vast3_camera_flying(const Vast3Camera *c)
{
    return c->flight.active;
}

bool vast3_camera_arrived(const Vast3Camera *c)
{
    return !c->flight.active && c->flight.duration > 0.0 && c->flight.time >= c->flight.duration;
}

double vast3_camera_dist(const Vast3Camera *c)
{
    return SDL_exp(c->log_dist);
}

/* The zoom eased one tick: the logarithm follows its goal with the time
 * constant 'ease' (1 - e^(-dt / ease) of the gap a tick), the same at every
 * scale. A zoom at a point scales the target about that point by the same
 * factor as the distance: the eye then scales about it too, and the point
 * stays on the same line of sight. */
static void ease_zoom(Vast3Camera *c, float dt)
{
    const double before = c->log_dist;
    const double gap = c->log_goal - before;
    double next = c->ease > 0.0f ? before + gap * (1.0 - SDL_exp(-(double)dt / (double)c->ease)) : c->log_goal;
    if (SDL_fabs(c->log_goal - next) < SETTLED) next = c->log_goal;
    c->log_dist = next;
    c->zoomed_at = c->zooming_at;
    if (c->zooming_at) {
        const double share = 1.0 - SDL_exp(next - before);   /* of the way from the target to the point */
        c->target = vast3_pos_move(c->target, dvec3_scale(vast3_pos_sub(c->zoom_at, c->target), share));
        if (next == c->log_goal) c->zooming_at = false;
    }
}

void vast3_camera_tick(Vast3Camera *c, float dt)
{
    c->prev_target = c->target;
    c->prev_log_dist = c->log_dist;
    c->prev_yaw = c->yaw;
    c->prev_pitch = c->pitch;
    c->zoomed_at = false;
    if (c->flight.active) vast3_flight_tick(c, dt);
    else ease_zoom(c, dt);
}

/* ---- The view --------------------------------------------------------------------- */

Vast3View vast3_camera_view(const Vast3Camera *c, float alpha)
{
    Vast3View v;
    const double a = (double)SDL_clamp(alpha, 0.0f, 1.0f);
    const double log_dist = c->prev_log_dist + (c->log_dist - c->prev_log_dist) * a;
    if (c->zoomed_at) {
        /* A tick of zoom at a point scaled the target about it by the same
         * factor as the distance: between ticks, the same scaling by the
         * part of that factor reached (the tick's own sum at alpha 1), so the
         * point stays put between ticks too. A straight blend would not:
         * the distance blends in its logarithm. */
        const double share = 1.0 - SDL_exp(log_dist - c->prev_log_dist);
        v.target = vast3_pos_move(c->prev_target, dvec3_scale(vast3_pos_sub(c->zoom_at, c->prev_target), share));
    } else {
        /* From this tick's target back towards the last: at alpha 1 exactly it. */
        v.target = vast3_pos_move(c->target, dvec3_scale(vast3_pos_sub(c->prev_target, c->target), 1.0 - a));
    }
    v.dist = SDL_exp(log_dist);
    v.unit = v.dist;
    const float yaw = c->prev_yaw + angle_delta(c->prev_yaw, c->yaw) * (float)a;
    const float pitch = c->prev_pitch + (c->pitch - c->prev_pitch) * (float)a;
    v.basis = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    /* The eye: back from the target along the way it looks, on the target's
     * anchor. The float forward widened to doubles is exact, so the target
     * is exactly ahead of the eye and lands in the middle of the picture. */
    v.eye = vast3_pos_move(v.target, dvec3_scale(dvec3_from_vec3(v.basis.forward), -v.dist));
    v.fov_x = c->fov_x;
    return v;
}

Vec3 vast3_view_place(const Vast3View *v, Vast3Pos p)
{
    return dvec3_to_vec3(dvec3_scale(vast3_pos_sub(p, v->eye), 1.0 / v->unit));
}

float vast3_view_length(const Vast3View *v, double metres)
{
    return (float)(metres / v->unit);
}

double vast3_view_metres_per_pixel(const Vast3View *v, float width)
{
    return 2.0 * v->dist * SDL_tan((double)v->fov_x * 0.5) / (double)SDL_max(width, 1.0f);
}

/* tan of half the field of view across (x) and up (y): the picture's shape
 * as depth3_view_projection takes it (the game area's). */
static void half_tans(const Vast3View *v, double *tx, double *ty)
{
    *tx = SDL_tan((double)v->fov_x * 0.5);
    *ty = *tx * (double)GAME_HEIGHT / (double)GAME_WIDTH;
}

DVec3 vast3_view_ray(const Vast3View *v, Vec2 at)
{
    double tx, ty;
    half_tans(v, &tx, &ty);
    const double x = ((double)at.x / (double)GAME_WIDTH * 2.0 - 1.0) * tx;
    const double y = (1.0 - (double)at.y / (double)GAME_HEIGHT * 2.0) * ty;
    const DVec3 f = dvec3_from_vec3(v->basis.forward), r = dvec3_from_vec3(v->basis.right), u = dvec3_from_vec3(v->basis.up);
    return dvec3_normalise(dvec3_add(f, dvec3_add(dvec3_scale(r, x), dvec3_scale(u, y))), f);
}

Vast3Pos vast3_view_pointer_point(const Vast3View *v, Vec2 at)
{
    const DVec3 ray = vast3_view_ray(v, at);
    const double along = dvec3_dot(ray, dvec3_from_vec3(v->basis.forward));   /* above 0: the ray is within the view */
    if (along < 1e-6) return v->target;
    return vast3_pos_move(v->eye, dvec3_scale(ray, v->dist / along));
}

bool vast3_view_project(const Vast3View *v, Vast3Pos p, Vec2 *at)
{
    const DVec3 d = vast3_pos_sub(p, v->eye);
    const double z = dvec3_dot(d, dvec3_from_vec3(v->basis.forward));
    if (!(z > 0.0)) return false;
    double tx, ty;
    half_tans(v, &tx, &ty);
    const double x = dvec3_dot(d, dvec3_from_vec3(v->basis.right)) / (z * tx);
    const double y = dvec3_dot(d, dvec3_from_vec3(v->basis.up)) / (z * ty);
    if (at != NULL) *at = vec2((float)((x * 0.5 + 0.5) * (double)GAME_WIDTH), (float)((0.5 - y * 0.5) * (double)GAME_HEIGHT));
    return true;
}
