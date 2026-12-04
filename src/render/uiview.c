/* =============================================================================
 * render/uiview.c: projecting through a UiView and back (see uiview.h)
 *
 * One piece of arithmetic serves every kind. A point is first described
 * FROM THE CAMERA: the difference p - eye is taken in doubles (so nothing
 * is lost far from the origin), then measured along the camera's right, up
 * and forward (three dot products). After that the numbers are small and
 * the kinds differ only in the last step:
 *   PERSPECTIVE  screen = centre + (right, -up) * focal / ahead
 *   ORTHO, FLAT  screen = centre + (right, -up) * scale
 *   STRIP        screen.x = centre.x + (the angle from the facing) * scale
 * The ray is the same step read backwards (as render3d/pick3d.c explains
 * for a View3).
 * ============================================================================= */

#include "render/uiview.h"

#include <SDL3/SDL.h>

/* A point described from the camera, in doubles. */
typedef struct FromCamera {
    double right, up, ahead;
} FromCamera;

static FromCamera from_camera(const UiView *v, DVec3 p)
{
    const DVec3 d = dvec3_sub(p, v->eye);   /* in doubles: exact to well under a millimetre at 1e9 m */
    return (FromCamera){
        .right = dvec3_dot(d, dvec3_from_vec3(v->right)),
        .up    = dvec3_dot(d, dvec3_from_vec3(v->up)),
        .ahead = dvec3_dot(d, dvec3_from_vec3(v->forward)),
    };
}

/* The parts every filler sets the same way. */
static UiView view_of(UiViewKind kind, DVec3 eye, Vec3 right, Vec3 up, Vec3 forward, float scale, float near, Vec2 centre)
{
    return (UiView){ .kind = kind, .scale = scale, .near = near, .half_fov = 0.0f, .centre = centre,
                     .right = right, .up = up, .forward = forward, .eye = eye };
}

float ui_view_focal(float fov_x, float width)
{
    return (width * 0.5f) / SDL_tanf(fov_x * 0.5f);
}

UiView ui_view_perspective(DVec3 eye, Vec3 right, Vec3 up, Vec3 forward, float focal, float near, Vec2 centre)
{
    return view_of(UI_VIEW_PERSPECTIVE, eye, right, up, forward, focal, near, centre);
}

UiView ui_view_ortho(DVec3 eye, Vec3 right, Vec3 up, Vec3 forward, float scale, float near, Vec2 centre)
{
    return view_of(UI_VIEW_ORTHO, eye, right, up, forward, scale, near, centre);
}

UiView ui_view_flat(Vec2 at, float zoom, Vec2 centre)
{
    /* A 2D world's y grows down the screen, so the view's "up" is -y; it
     * looks along +z, into the screen. */
    return view_of(UI_VIEW_FLAT, dvec3((double)at.x, (double)at.y, 0.0), vec3(1.0f, 0.0f, 0.0f), vec3(0.0f, -1.0f, 0.0f),
                   vec3(0.0f, 0.0f, 1.0f), zoom > 0.0f ? zoom : 1.0f, 0.0f, centre);
}

UiView ui_view_strip(Vec2 eye, float facing, float fov, float x0, float x1, float cy)
{
    const float c = SDL_cosf(facing), s = SDL_sinf(facing);
    /* 'right' is the facing a quarter turn on: where the angle grows to. */
    UiView v = view_of(UI_VIEW_STRIP, dvec3((double)eye.x, (double)eye.y, 0.0), vec3(-s, c, 0.0f), vec3(0.0f, 0.0f, 1.0f),
                       vec3(c, s, 0.0f), fov > 0.0f ? (x1 - x0) / fov : 0.0f, 0.0f, vec2((x0 + x1) * 0.5f, cy));
    v.half_fov = fov * 0.5f;
    return v;
}

bool ui_view_project(const UiView *v, DVec3 p, Vec2 *screen, double *ahead)
{
    const FromCamera c = from_camera(v, p);
    double x, y, far = c.ahead;
    if (v->kind == UI_VIEW_STRIP) {
        far = SDL_sqrt(c.right * c.right + c.ahead * c.ahead);
        if (far <= (double)v->near) return false;            /* at the eye itself: no direction */
        const double angle = SDL_atan2(c.right, c.ahead);
        if (SDL_fabs(angle) > (double)v->half_fov) return false;
        x = angle * (double)v->scale;
        y = 0.0;
    } else {
        if (v->kind != UI_VIEW_FLAT && c.ahead < (double)v->near) return false;
        /* Perspective divides by the distance ahead: twice as far, half as
         * far from the middle. The others keep one scale at every depth. */
        const double k = v->kind == UI_VIEW_PERSPECTIVE ? (double)v->scale / c.ahead : (double)v->scale;
        x = c.right * k;
        y = -c.up * k;                                       /* the screen's y grows DOWN */
    }
    if (screen != NULL) *screen = vec2(v->centre.x + (float)x, v->centre.y + (float)y);
    if (ahead != NULL) *ahead = far;
    return true;
}

UiRay ui_view_ray(const UiView *v, Vec2 screen)
{
    const float dx = screen.x - v->centre.x;
    const float dy = v->centre.y - screen.y;   /* up is minus on the screen */
    UiRay ray = { .origin = v->eye, .dir = v->forward };
    if (v->scale <= 0.0f) return ray;          /* an unfilled view: straight ahead, no division by 0 */
    switch (v->kind) {
    case UI_VIEW_PERSPECTIVE:
        ray.dir = ui_ray_dir(v->right, v->up, v->forward, dx / v->scale, dy / v->scale);
        break;
    case UI_VIEW_STRIP: {
        const float angle = dx / v->scale;
        ray.dir = vec3_add(vec3_scale(v->forward, SDL_cosf(angle)), vec3_scale(v->right, SDL_sinf(angle)));
        break;
    }
    case UI_VIEW_ORTHO:
    case UI_VIEW_FLAT: {
        /* The small offset beside the eye is added to it in doubles. */
        const Vec3 beside = vec3_add(vec3_scale(v->right, dx / v->scale), vec3_scale(v->up, dy / v->scale));
        ray.origin = dvec3_add(v->eye, dvec3_from_vec3(beside));
        break;
    }
    }
    return ray;
}

int ui_view_pick_nearest(const UiView *v, const DVec3 *points, int count, Vec2 pointer, float radius)
{
    UiPick pick = ui_pick_begin(radius);
    for (int i = 0; i < count; i++) {
        Vec2 s;
        double ahead = 0.0;
        if (ui_view_project(v, points[i], &s, &ahead)) ui_pick_offer(&pick, i, s, (float)ahead, pointer);
    }
    return pick.best;
}

int ui_view_pick_nearest3(const UiView *v, const Vec3 *points, int count, Vec2 pointer, float radius)
{
    UiPick pick = ui_pick_begin(radius);
    for (int i = 0; i < count; i++) {
        Vec2 s;
        double ahead = 0.0;
        if (ui_view_project(v, dvec3_from_vec3(points[i]), &s, &ahead)) ui_pick_offer(&pick, i, s, (float)ahead, pointer);
    }
    return pick.best;
}
