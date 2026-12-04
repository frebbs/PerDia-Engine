/* =============================================================================
 * physics/mover3d.c: brushes that move (see mover3d.h)
 *
 * Every function here shifts the question back by the mover's offset and
 * asks physics/brush3d.c about the brush where it stands at rest.
 * ============================================================================= */
#include "physics/mover3d.h"

#include <SDL3/SDL.h>

void mover3_init(Mover3 *m, const Brush3 *shape)
{
    m->shape = *shape;   /* a struct assignment copies all its bytes: the planes array too */
    m->offset = vec3(0, 0, 0);
    m->passable = false;
}

Vec3 mover3_slide_offset(Vec3 slide, float amount)
{
    return vec3_scale(slide, SDL_clamp(amount, 0.0f, 1.0f));
}

void mover3_clip(Trace3 *t, const Brush3 *shape, Vec3 offset, int hit, Vec3 start, Vec3 end, Vec3 half)
{
    /* The move seen from the solid: shifted back by how far it was moved. */
    const Vec3 s = vec3_sub(start, offset), e = vec3_sub(end, offset);
    if (brush3_trace_may_touch(shape, s, e, half)) brush3_trace_clip(t, shape, hit, s, e, half);
}

bool mover3_contains(const Brush3 *shape, Vec3 offset, Vec3 p, float margin)
{
    return brush3_contains(shape, vec3_sub(p, offset), margin);
}

void mover3_trace(Trace3 *t, const Mover3 *movers, int count, int first_hit, Vec3 start, Vec3 end, Vec3 half)
{
    for (int k = 0; k < count && !t->all_solid; k++) {
        const Mover3 *m = &movers[k];
        if (!m->passable) mover3_clip(t, &m->shape, m->offset, first_hit + k, start, end, half);
    }
}

bool mover3_point_solid(const Mover3 *movers, int count, Vec3 p, float margin)
{
    for (int k = 0; k < count; k++) {
        if (!movers[k].passable && mover3_contains(&movers[k].shape, movers[k].offset, p, margin)) return true;
    }
    return false;
}

int mover3_index(int hit, int first_hit, int count)
{
    const int k = hit - first_hit;
    return (k >= 0 && k < count) ? k : -1;
}
