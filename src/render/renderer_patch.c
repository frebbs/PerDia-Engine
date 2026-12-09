/* =============================================================================
 * render/renderer_patch.c: changing shapes already in the batch (see
 * renderer_patch.h)
 *
 * The batch is the array 'r->vertices' with 'r->vertex_count' vertices in
 * it: the mapped GPU transfer buffer in a real frame, the test's own array
 * in a collecting renderer. Either way it is ordinary memory until
 * renderer_end_frame uploads it, so a vertex written earlier can be written
 * again. This file writes only inside [0, vertex_count): it never adds a
 * vertex and never touches the draw runs. (A clip's box is a field of the
 * Renderer the runs only name by number, so it too can be written again.)
 * ============================================================================= */

#include "render/renderer_patch.h"

#include "render/layer.h"   /* a round rectangle's vertices */

Uint32 renderer_mark(const Renderer *r)
{
    return r->vertices != NULL ? r->vertex_count : 0u;
}

/* One corner written over vertex 'vx': the same two steps as a drawn point
 * (render/renderer_scale.c): the scale in force, then the offset. u and v
 * are not touched. */
static void rewrite_vertex(const Renderer *r, Vertex *vx, float x, float y, Color c)
{
    vx->x = x * r->scale + r->scale_shift.x + r->offset.x;
    vx->y = y * r->scale + r->scale_shift.y + r->offset.y;
    vx->r = c.r;  vx->g = c.g;  vx->b = c.b;  vx->a = c.a;
}

void renderer_rewrite_rect(Renderer *r, Uint32 first, Vec2 center, float w, float h, Color c)
{
    /* 'first + 6 > count' could wrap round for a huge 'first': compare the
     * other way about, with numbers that cannot. */
    if (r->vertices == NULL || r->vertex_count < 6u || first > r->vertex_count - 6u) return;
    const float x0 = center.x - w * 0.5f, x1 = center.x + w * 0.5f;
    const float y0 = center.y - h * 0.5f, y1 = center.y + h * 0.5f;
    Vertex *v = &r->vertices[first];   /* the address of the first of the six */
    /* The order renderer_rect uses: top-left, top-right, bottom-right; then
     * top-left, bottom-right, bottom-left. */
    rewrite_vertex(r, &v[0], x0, y0, c);
    rewrite_vertex(r, &v[1], x1, y0, c);
    rewrite_vertex(r, &v[2], x1, y1, c);
    rewrite_vertex(r, &v[3], x0, y0, c);
    rewrite_vertex(r, &v[4], x1, y1, c);
    rewrite_vertex(r, &v[5], x0, y1, c);
}

void renderer_shift(Renderer *r, Uint32 first, Vec2 by)
{
    if (r->vertices == NULL || (by.x == 0.0f && by.y == 0.0f)) return;
    const float dx = by.x * r->scale, dy = by.y * r->scale;
    for (Uint32 i = first; i < r->vertex_count; i++) {
        r->vertices[i].x += dx;
        r->vertices[i].y += dy;
    }
}

void renderer_rewrite_clip(Renderer *r, Uint8 number, RenderClip clip)
{
    if (number == 0 || number >= r->clip_count) return;
    clip.x = clip.x * r->scale + r->scale_shift.x + r->offset.x;   /* as renderer_set_clip takes it (render/layer.c) */
    clip.y = clip.y * r->scale + r->scale_shift.y + r->offset.y;
    clip.w *= r->scale;
    clip.h *= r->scale;
    clip.fade_top *= r->scale;
    clip.fade_bottom *= r->scale;
    r->clips[number] = clip;
}

void renderer_rewrite_round_rect(Renderer *r, Uint32 first, Vec2 center, float w, float h, float radius, Color c)
{
    const Uint32 n = (Uint32)RENDERER_ROUND_RECT_VERTICES;
    if (r->vertices == NULL || r->vertex_count < n || first > r->vertex_count - n) return;
    Vec2 pos[RENDERER_ROUND_RECT_VERTICES], uv[RENDERER_ROUND_RECT_VERTICES];
    renderer_round_rect_points(center, w, h, radius, pos, uv);
    for (Uint32 i = 0; i < n; i++) {
        Vertex *vx = &r->vertices[first + i];
        rewrite_vertex(r, vx, pos[i].x, pos[i].y, c);
        vx->u = uv[i].x;   /* the corners' quarter circles move with the size */
        vx->v = uv[i].y;
    }
}
