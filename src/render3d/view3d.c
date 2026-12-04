/* =============================================================================
 * render3d/view3d.c: the perspective and orthographic projections (see
 * view3d.h)
 *
 * A point is described from the camera in two turns. First the YAW: how far
 * it is to the camera's right and ahead over the ground. Then the PITCH:
 * the camera's view is tipped down, so "ahead" and "up" mix. Dividing by
 * "ahead" then gives perspective: twice as far away is half as far from the
 * middle of the screen. An orthographic camera skips the division: the
 * scale is the same at every depth.
 * ============================================================================= */

#include "render3d/view3d.h"

#include <SDL3/SDL.h>

void view3_init(View3 *v, Vec3 eye, float yaw, float pitch, float fov, Vec2 screen, Vec2 centre, float near)
{
    v->eye = eye;
    v->sin_yaw = SDL_sinf(yaw);
    v->cos_yaw = SDL_cosf(yaw);
    v->sin_pitch = SDL_sinf(pitch);
    v->cos_pitch = SDL_cosf(pitch);
    /* Half the screen's width is seen at half the field of view's angle. */
    v->focal = (screen.x * 0.5f) / SDL_tanf(fov * 0.5f);
    v->screen = screen;
    v->centre = centre;
    v->near = near;
    v->ortho = 0.0f;   /* perspective until view3_set_ortho */
}

void view3_set_ortho(View3 *v, float half_height)
{
    /* Half the screen's height shows 'half_height' world units. */
    v->ortho = half_height > 0.0f ? (v->screen.y * 0.5f) / half_height : 0.0f;
}

float view3_scale(const View3 *v, float depth)
{
    if (v->ortho > 0.0f) return v->ortho;
    return v->focal / SDL_max(depth, v->near);
}

Vec3 view3_forward(const View3 *v)
{
    /* Level forward tipped down by the pitch (view3_from_camera's 'ahead'). */
    return vec3(v->sin_yaw * v->cos_pitch, -v->sin_pitch, v->cos_yaw * v->cos_pitch);
}

Vec3 view3_up(const View3 *v)
{
    return vec3(v->sin_yaw * v->sin_pitch, v->cos_pitch, v->cos_yaw * v->sin_pitch);
}

Vec3 view3_forward_flat(const View3 *v)
{
    return vec3(v->sin_yaw, 0.0f, v->cos_yaw);   /* yaw 0: north (+z); a quarter turn: east (+x) */
}

Vec3 view3_right(const View3 *v)
{
    return vec3(v->cos_yaw, 0.0f, -v->sin_yaw);  /* a quarter turn clockwise from the facing, seen from above */
}

View3Point view3_from_camera(const View3 *v, Vec3 p)
{
    const Vec3 d = vec3_sub(p, v->eye);
    const float right = vec3_dot(d, view3_right(v));
    const float level = vec3_dot(d, view3_forward_flat(v));   /* ahead, over the ground */
    /* The pitch: the camera's "ahead" is tipped down, its "up" tipped forward. */
    return (View3Point){
        .right = right,
        .up    = d.y * v->cos_pitch + level * v->sin_pitch,
        .ahead = level * v->cos_pitch - d.y * v->sin_pitch,
    };
}

float view3_depth(const View3 *v, Vec3 p)
{
    return view3_from_camera(v, p).ahead;
}

bool view3_project(const View3 *v, Vec3 p, Vec2 *screen, float *depth)
{
    const View3Point c = view3_from_camera(v, p);
    if (c.ahead < v->near) return false;
    const float k = view3_scale(v, c.ahead);
    /* The screen's y grows DOWNWARDS, so "up" is subtracted. */
    screen->x = v->centre.x + c.right * k;
    screen->y = v->centre.y - c.up * k;
    if (depth != NULL) *depth = c.ahead;
    return true;
}

bool view3_sphere_visible(const View3 *v, Vec3 centre, float radius, float far)
{
    const View3Point c = view3_from_camera(v, centre);
    if (c.ahead + radius < v->near || c.ahead - radius > far) return false;
    /* At distance 'ahead' the screen shows this far to each side and up and
     * down (in world units): the screen's extent divided by the scale
     * there (ahead / focal in perspective). The ball shows if it reaches
     * inside that. */
    const float k = v->ortho > 0.0f ? 1.0f / v->ortho : SDL_max(c.ahead + radius, v->near) / v->focal;
    const float left = v->centre.x * k, right = (v->screen.x - v->centre.x) * k;
    const float top = v->centre.y * k, bottom = (v->screen.y - v->centre.y) * k;
    return c.right + radius >= -left && c.right - radius <= right
        && c.up - radius <= top && c.up + radius >= -bottom;
}
