/* =============================================================================
 * render3d/depth3d_vast.c: a vast-scale view handed to the lit pass (see
 * render3d/depth3d_vast.h)
 * ============================================================================= */
#include "render3d/depth3d_vast.h"

void vast3_scene(const Vast3View *v, Depth3Scene *scene)
{
    scene->eye = vec3(0.0f, 0.0f, 0.0f);   /* everything is drawn relative to the eye */
    scene->view = v->basis;
    scene->fov_x = v->fov_x;
    /* The target is one unit ahead: the near plane a share of that. */
    scene->near = (float)VAST3_NEAR_SHARE;
}

void vast3_points_chunks(const Vast3View *v, Vast3Pos middle, const DVec3 *chunk_middles, Uint32 count, Uint32 chunk_points,
                         double unit, Vec3 *offsets, Depth3Points *set)
{
    for (Uint32 i = 0; i < count; i++) offsets[i] = vast3_view_place(v, vast3_pos_move(middle, chunk_middles[i]));
    set->chunks = offsets;
    set->chunk_count = count;
    set->chunk_points = chunk_points;
    set->scale = (float)(unit / v->unit);
}

void vast3_points_frame(const Vast3View *v, Vast3Pos middle, double unit, Depth3Points *set)
{
    set->offset = vast3_view_place(v, middle);
    set->scale = (float)(unit / v->unit);
}
