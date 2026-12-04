/* =============================================================================
 * render3d/billboard.c: upright pictures in a 3D view (see billboard.h)
 *
 * The bottom middle and the top middle are projected; the picture's height
 * on the screen is the distance between them (so a picture seen from above
 * looks shorter, as a real upright thing does), and its width is its width
 * in the world times the perspective at its base. Two textured triangles
 * draw it.
 *
 * Through a rolled camera the width is not simply "across the screen": it
 * runs along a level direction of the world, which on the screen is turned
 * with the roll. Both forms end in draw_quad, which takes that sideways
 * step already on the screen.
 * ============================================================================= */

#include "render3d/billboard.h"

#include <SDL3/SDL.h>

/* The picture's four corners: the bottom and top middles, each moved by
 * 'side' (half the width, on the screen) to the left and the right. */
static void draw_quad(Renderer *r, const Texture *tex, Vec2 bottom, Vec2 top, Vec2 side, Vec2 uv0, Vec2 uv1,
                      Color tint)
{
    const Vec2 bl = vec2(bottom.x - side.x, bottom.y - side.y), br = vec2(bottom.x + side.x, bottom.y + side.y);
    const Vec2 tl = vec2(top.x - side.x, top.y - side.y), tr = vec2(top.x + side.x, top.y + side.y);
    const Vec2 t_tl = uv0, t_br = uv1, t_tr = vec2(uv1.x, uv0.y), t_bl = vec2(uv0.x, uv1.y);
    renderer_textured_triangle(r, tex, tl, tr, br, t_tl, t_tr, t_br, tint);
    renderer_textured_triangle(r, tex, tl, br, bl, t_tl, t_br, t_bl, tint);
}

bool billboard3_draw(Renderer *r, const View3 *v, const Texture *tex, Vec3 base, float width, float height,
                     Vec2 uv0, Vec2 uv1, Color tint)
{
    if (tex == NULL || tex->gpu_texture == NULL) return false;
    Vec2 bottom, top;
    float depth = 0.0f;
    if (!view3_project(v, base, &bottom, &depth)) return false;
    if (!view3_project(v, vec3_add(base, vec3(0.0f, height, 0.0f)), &top, NULL)) return false;
    const float half = width * 0.5f * view3_scale(v, depth);
    draw_quad(r, tex, bottom, top, vec2(half, 0.0f), uv0, uv1, tint);
    return true;
}

bool billboard3_draw_roll(Renderer *r, const View3R *v, const Texture *tex, Vec3 base, float width, float height,
                          Vec2 uv0, Vec2 uv1, Color tint)
{
    if (tex == NULL || tex->gpu_texture == NULL) return false;
    Vec2 bottom, top;
    float depth = 0.0f;
    if (!view3r_project(v, base, &bottom, &depth)) return false;
    if (!view3r_project(v, vec3_add(base, vec3(0.0f, height, 0.0f)), &top, NULL)) return false;
    /* The level direction across the view: the un-rolled camera's right
     * (view3_right of the base). It is at right angles to the camera's
     * forward, so on the screen it is just its right and up parts in the
     * rolled camera, scaled by the perspective at the base (y grows DOWN,
     * so "up" is subtracted). With no roll that is (half, 0), as above. */
    const Vec3 level = view3_right(&v->base);
    const float half = width * 0.5f * view3_scale(&v->base, depth);
    const Vec2 side = vec2(vec3_dot(level, v->basis.right) * half, -vec3_dot(level, v->basis.up) * half);
    draw_quad(r, tex, bottom, top, side, uv0, uv1, tint);
    return true;
}
