/* =============================================================================
 * render/renderer_scale.c: where the renderer puts what is drawn (offset, scale)
 *
 * Every point a drawing function hands the renderer goes through two steps
 * before it lands in the batch (renderer.c's push_vertex_uv):
 *     p * scale + scale_shift      the SCALE in force (a camera's zoom, an
 *                                  object drawn smaller around its middle)
 *     ... + offset                 the OFFSET (screen shake, a camera's pan)
 *
 * The scale is kept as a factor and a shift rather than as "a centre and a
 * factor" because two of them in a row are again one of them:
 *     outer(inner(p)) = (p * k + c) * s + b = p * (k * s) + (c * s + b)
 * That is what lets renderer_push_scale draw something at WORLD_SCALE inside
 * a camera's zoom without losing the zoom: it multiplies, and its pop puts
 * the old pair back. renderer_set_scale, by contrast, replaces the pair.
 *
 * The state is three fields of the Renderer (renderer.h); this file only
 * reads and writes them. Nothing allocates; a RendererScale is a plain value.
 * ============================================================================= */

#include "render/renderer.h"

void renderer_set_offset(Renderer *r, Vec2 offset)
{
    r->offset = offset;
}

void renderer_set_scale(Renderer *r, Vec2 center, float scale)
{
    /* center + (p - center) * scale  ==  p * scale + center * (1 - scale) */
    r->scale       = scale;
    r->scale_shift = vec2_scale(center, 1.0f - scale);
}

void renderer_reset_scale(Renderer *r)
{
    r->scale       = 1.0f;
    r->scale_shift = vec2(0.0f, 0.0f);
}

RendererScale renderer_push_scale(Renderer *r, Vec2 center, float scale)
{
    const RendererScale before = { r->scale_shift, r->scale };
    /* The new scale on its own is p * scale + center * (1 - scale); fed
     * through the one in force (q * s + b) it becomes
     * p * (scale * s) + center * (1 - scale) * s + b. */
    const Vec2 inner_shift = vec2_scale(center, 1.0f - scale);
    r->scale_shift = vec2_add(vec2_scale(inner_shift, before.scale), before.shift);
    r->scale       = scale * before.scale;
    return before;
}

void renderer_pop_scale(Renderer *r, RendererScale before)
{
    r->scale       = before.scale;
    r->scale_shift = before.shift;
}
