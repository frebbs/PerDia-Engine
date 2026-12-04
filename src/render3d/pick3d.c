/* =============================================================================
 * render3d/pick3d.c: screen rays and picking (see pick3d.h)
 *
 * Unprojecting is view3_project read backwards. Projecting puts a point
 * that is 'right' to the side and 'up' above the view's middle, 'ahead'
 * along it, at
 *     screen.x = centre.x + right * k,   screen.y = centre.y - up * k
 * with k = view3_scale: focal / ahead in perspective, a fixed number in an
 * orthographic view. So from a screen place:
 *     right / k = (screen.x - centre.x) / ...   and the same for up.
 * In perspective k depends on 'ahead', so only the RATIO right / ahead is
 * known: a direction (1 ahead, so much right and up) from the eye. In an
 * orthographic view k is known, so right and up are known outright and
 * 'ahead' is anything: a line straight along the view.
 * ============================================================================= */

#include "render3d/pick3d.h"

#include <SDL3/SDL.h>
#include "render/uiview.h"

/* The ray through 'screen' for a camera whose eye, scale and middle are in
 * 'base' and whose right, up and forward are 'basis'. Both read only. */
static Ray3 screen_ray(const View3 *base, const Basis3 *basis, Vec2 screen)
{
    const float dx = screen.x - base->centre.x;
    const float dy = base->centre.y - screen.y;   /* the screen's y grows DOWN: up is minus */
    Ray3 ray;
    if (base->ortho > 0.0f) {
        const float right = dx / base->ortho, up = dy / base->ortho;
        ray.origin = vec3_add(base->eye, vec3_add(vec3_scale(basis->right, right), vec3_scale(basis->up, up)));
        ray.dir = basis->forward;
    } else {
        /* One unit ahead, so much right and up: the direction, made length 1
         * (render/uiview.h's ui_ray_dir: the interface's seam fans its rays
         * out the same way). */
        ray.origin = base->eye;
        ray.dir = ui_ray_dir(basis->right, basis->up, basis->forward, dx / base->focal, dy / base->focal);
    }
    return ray;
}

Ray3 view3_screen_ray(const View3 *v, Vec2 screen)
{
    /* A View3's right, up and forward, as the rolling camera holds them. */
    const Basis3 basis = { .right = view3_right(v), .up = view3_up(v), .forward = view3_forward(v) };
    return screen_ray(v, &basis, screen);
}

Ray3 view3r_screen_ray(const View3R *v, Vec2 screen)
{
    return screen_ray(&v->base, &v->basis, screen);
}

bool view3_screen_ground(const View3 *v, Vec2 screen, float h, Vec3 *at)
{
    Hit3 hit;
    if (!ray3_ground(view3_screen_ray(v, screen), h, &hit)) return false;
    *at = hit.point;
    return true;
}

/* The picking loop, written once: 'project' is view3_project or
 * view3r_project, called with 'view' (a FUNCTION POINTER and the camera
 * as 'const void *', as particle3d.c draws through either). */
typedef bool (*PickProjectFn)(const void *view, Vec3 p, Vec2 *screen, float *depth);

static int pick_nearest(PickProjectFn project, const void *view, const Vec3 *points, int count, Vec2 pointer, float max_px)
{
    /* Which candidate is kept (the nearest, then the one in front, then the
     * lower index) is render/uiview.h's UiPick: ui_view_pick_nearest keeps
     * its choice the same way, so the two never disagree on a rule. */
    UiPick pick = ui_pick_begin(max_px);
    for (int i = 0; i < count; i++) {
        Vec2 s;
        float depth = 0.0f;
        if (project(view, points[i], &s, &depth)) ui_pick_offer(&pick, i, s, depth, pointer);
    }
    return pick.best;
}

static bool project_flat(const void *view, Vec3 p, Vec2 *screen, float *depth)
{
    return view3_project((const View3 *)view, p, screen, depth);
}

static bool project_roll(const void *view, Vec3 p, Vec2 *screen, float *depth)
{
    return view3r_project((const View3R *)view, p, screen, depth);
}

int view3_pick_nearest(const View3 *v, const Vec3 *points, int count, Vec2 pointer, float max_px)
{
    return pick_nearest(project_flat, v, points, count, pointer, max_px);
}

int view3r_pick_nearest(const View3R *v, const Vec3 *points, int count, Vec2 pointer, float max_px)
{
    return pick_nearest(project_roll, v, points, count, pointer, max_px);
}
