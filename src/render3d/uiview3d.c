/* =============================================================================
 * render3d/uiview3d.c: a UiView from a View3 or a View3R (see uiview3d.h)
 *
 * A View3 keeps its turn as the sine and cosine of a yaw and a pitch; its
 * right, up and forward come from view3_right, view3_up and view3_forward.
 * A View3R holds them as its basis. Either way the UiView is the same
 * plain numbers: the eye (the origin plus the view's float eye, added in
 * doubles), the three directions, and the focal length or the
 * orthographic scale.
 * ============================================================================= */

#include "render3d/uiview3d.h"

/* The view whose eye, scale, near plane and middle are 'base' and whose
 * directions are 'b' (both only read), measured from 'origin'. */
static UiView from_base(const View3 *base, const Basis3 *b, DVec3 origin)
{
    const DVec3 eye = dvec3_add(origin, dvec3_from_vec3(base->eye));
    if (base->ortho > 0.0f) return ui_view_ortho(eye, b->right, b->up, b->forward, base->ortho, base->near, base->centre);
    return ui_view_perspective(eye, b->right, b->up, b->forward, base->focal, base->near, base->centre);
}

UiView ui_view_from_view3_at(const View3 *v, DVec3 origin)
{
    const Basis3 b = { .right = view3_right(v), .up = view3_up(v), .forward = view3_forward(v) };
    return from_base(v, &b, origin);
}

UiView ui_view_from_view3(const View3 *v)
{
    return ui_view_from_view3_at(v, dvec3(0.0, 0.0, 0.0));
}

UiView ui_view_from_view3r_at(const View3R *v, DVec3 origin)
{
    return from_base(&v->base, &v->basis, origin);
}

UiView ui_view_from_view3r(const View3R *v)
{
    return ui_view_from_view3r_at(v, dvec3(0.0, 0.0, 0.0));
}

Ray3 ui_ray_local(UiRay ray, DVec3 origin)
{
    return (Ray3){ dvec3_relative(ray.origin, origin), ray.dir };
}
