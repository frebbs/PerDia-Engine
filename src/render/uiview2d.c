/* =============================================================================
 * render/uiview2d.c: a UiView from a Camera or an eye-view (see uiview2d.h)
 *
 * Both only hand their numbers to render/uiview.h's plain fillers: the
 * arithmetic of projecting is there, written once for every renderer.
 * ============================================================================= */

#include "render/uiview2d.h"

#include "core/config.h"

UiView ui_view_from_camera(const Camera *c, float alpha)
{
    /* The same point camera_begin puts at the middle of the screen. */
    const Vec2 at = vec2_lerp(c->prev_pos, c->pos, alpha);
    return ui_view_flat(at, c->zoom, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f));
}

UiView ui_view_from_eyeview(const EyeViewEye *eye, const EyeViewStrip *strip)
{
    return ui_view_strip(eye->pos, eye->facing, eye->fov, strip->x0, strip->x1, strip->cy);
}
