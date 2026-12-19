/* =============================================================================
 * physics/block3d_trace.c: a block grid as Trace3 traces (see block3d_trace.h)
 * ============================================================================= */
#include "physics/block3d_trace.h"

#include <SDL3/SDL.h>

/* The walking body's ground probe is sized by the brush trace's gap; the
 * grid's sweep stops the same distance short of a face (BLOCK3_SWEEP_GAP ==
 * BRUSH3_TRACE_EPSILON: tests/test_block3d_rays.c checks it, as C cannot
 * compare floating constants at compile time). */

void block3_trace_clip(Trace3 *t, const Block3Frame *f, int hit_base, Vec3 start, Vec3 end, Vec3 half)
{
    if (t->all_solid) return;   /* already refused: nothing narrows it further */
    const Block3Sweep s = block3_sweep(f, start, end, half);
    const int hit = hit_base + (int)block3_kind_of(s.value);
    if (s.start_solid) t->start_solid = true;
    if (s.all_solid) {
        t->all_solid = true;
        t->fraction = 0.0f;
        t->hit = hit;
        return;
    }
    if (s.hit && s.fraction < t->fraction) {
        t->fraction = s.fraction;
        t->normal = s.normal;
        t->hit = hit;
    }
}

void block3_pmove_trace(void *user, Vec3 start, Vec3 end, Vec3 half, Trace3 *out)
{
    brush3_trace_begin(out);
    block3_trace_clip(out, (const Block3Frame *)user, 0, start, end, half);
    brush3_trace_finish(out, start, end);
}

void block3_point_trace(void *user, Vec3 a, Vec3 b, Trace3 *out)
{
    block3_pmove_trace(user, a, b, vec3(0, 0, 0), out);
}
