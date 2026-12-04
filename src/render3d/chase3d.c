/* =============================================================================
 * render3d/chase3d.c: the chase camera (see chase3d.h)
 * ============================================================================= */

#include "render3d/chase3d.h"

#include <SDL3/SDL.h>

Vec3 chase3_eye(Quat q, Vec3 pos, Chase3Offset offset)
{
    const Basis3 b = quat_to_basis(q);
    Vec3 off = vec3_add(vec3_scale(b.forward, offset.forward), vec3_scale(b.up, offset.up));
    if (offset.right != 0.0f) off = vec3_add(off, vec3_scale(b.right, offset.right));
    return vec3_add(pos, off);
}

void chase3_place(Chase3 *c, Quat q, Vec3 pos, Chase3Offset offset)
{
    c->q = c->prev_q = q;
    c->pos = c->prev_pos = chase3_eye(q, pos, offset);
}

void chase3_begin_tick(Chase3 *c)
{
    c->prev_pos = c->pos;
    c->prev_q = c->q;
}

void chase3_follow(Chase3 *c, Quat q, Vec3 pos, Chase3Offset offset, float rate, bool rigid, float dt)
{
    if (rigid) {
        c->q = q;
    } else {
        /* A share of the way each tick that gives the same feel at any tick rate. */
        const float k = 1.0f - SDL_expf(-rate * dt);
        c->q = quat_nlerp(c->q, q, k);
    }
    c->pos = chase3_eye(c->q, pos, offset);
}

Vec3 chase3_eye_at(const Chase3 *c, float alpha)
{
    return vec3_lerp(c->prev_pos, c->pos, alpha);
}

Basis3 chase3_basis_at(const Chase3 *c, float alpha)
{
    return quat_to_basis(quat_nlerp(c->prev_q, c->q, alpha));
}

Chase3Offset chase3_offset_default(void)
{
    return (Chase3Offset){ .right = 0.0f, .up = 20.0f, .forward = -72.0f };
}
