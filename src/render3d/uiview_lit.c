/* =============================================================================
 * render3d/uiview_lit.c: a UiView from a Depth3Scene (see uiview_lit.h)
 *
 * The lit pass projects with a matrix (depth3_view_projection): clip x is
 * right / ahead / tan(fov_x / 2), and clip y the same times the picture's
 * shape (16:9). Turned into screen units, both are (right or up) / ahead
 * times ONE number, half the screen's width over tan(fov_x / 2): the focal
 * length a View3 has. So the lit camera is a plain perspective UiView.
 * ============================================================================= */

#include "render3d/uiview_lit.h"

#include "core/config.h"

UiView ui_view_from_depth3_at(const Depth3Scene *scene, DVec3 origin)
{
    const Vec2 centre = vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f);
    return ui_view_perspective(dvec3_add(origin, dvec3_from_vec3(scene->eye)), scene->view.right, scene->view.up,
                               scene->view.forward, ui_view_focal(scene->fov_x, (float)GAME_WIDTH), scene->near, centre);
}

UiView ui_view_from_depth3(const Depth3Scene *scene)
{
    return ui_view_from_depth3_at(scene, dvec3(0.0, 0.0, 0.0));
}
