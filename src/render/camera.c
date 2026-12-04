/* =============================================================================
 * render/camera.c: a view onto a world bigger than the screen (see camera.h)
 * ============================================================================= */

#include "render/camera.h"

#include <SDL3/SDL.h>
#include "core/config.h"

static const Vec2 SCREEN_CENTRE = { (float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f };

void camera_init(Camera *c, Vec2 pos)
{
    c->pos = c->prev_pos = pos;
    c->zoom = 1.0f;
}

void camera_follow(Camera *c, Vec2 target, float rate, float dt)
{
    c->prev_pos = c->pos;
    c->pos = vec2_lerp(c->pos, target, SDL_clamp(rate * dt, 0.0f, 1.0f));
}

/* Half the view's size, in world units: zoomed out, the view covers more. */
static Vec2 half_view(const Camera *c)
{
    const float zoom = c->zoom > 0.0f ? c->zoom : 1.0f;
    return vec2(SCREEN_CENTRE.x / zoom, SCREEN_CENTRE.y / zoom);
}

/* One axis of camera_clamp: 'pos' kept so that pos - half >= lo and
 * pos + half <= hi; if the world is smaller than the view, its middle. */
static float clamp_axis(float pos, float half, float lo, float hi)
{
    if (hi - lo <= half * 2.0f) return (lo + hi) * 0.5f;
    return clampf(pos, lo + half, hi - half);
}

void camera_clamp(Camera *c, Vec2 min, Vec2 max)
{
    const Vec2 half = half_view(c);
    c->pos.x = clamp_axis(c->pos.x, half.x, min.x, max.x);
    c->pos.y = clamp_axis(c->pos.y, half.y, min.y, max.y);
}

void camera_view(const Camera *c, Vec2 *top_left, Vec2 *bottom_right)
{
    const Vec2 half = half_view(c);
    *top_left     = vec2_sub(c->pos, half);   /* '*top_left': write into the caller's variable */
    *bottom_right = vec2_add(c->pos, half);
}

Vec2 camera_to_screen(const Camera *c, Vec2 world)
{
    const float zoom = c->zoom > 0.0f ? c->zoom : 1.0f;
    return vec2_add(SCREEN_CENTRE, vec2_scale(vec2_sub(world, c->pos), zoom));
}

Vec2 camera_to_world(const Camera *c, Vec2 screen)
{
    const float zoom = c->zoom > 0.0f ? c->zoom : 1.0f;
    return vec2_add(c->pos, vec2_scale(vec2_sub(screen, SCREEN_CENTRE), 1.0f / zoom));
}

void camera_begin(const Camera *c, Renderer *r, float alpha, Vec2 shake)
{
    /* The renderer turns a point p into: centre + (p - centre) * scale + offset.
     * With centre = the camera's place and offset = screen centre - that
     * place, a world point comes out at screen centre + (p - place) * zoom. */
    const Vec2 at = vec2_lerp(c->prev_pos, c->pos, alpha);
    renderer_set_scale(r, at, c->zoom > 0.0f ? c->zoom : 1.0f);
    renderer_set_offset(r, vec2_add(vec2_sub(SCREEN_CENTRE, at), shake));
}

void camera_end(Renderer *r)
{
    renderer_reset_scale(r);
    renderer_set_offset(r, vec2(0.0f, 0.0f));
}
