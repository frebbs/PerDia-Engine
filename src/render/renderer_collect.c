/* =============================================================================
 * render/renderer_collect.c: the renderer's collecting mode, for tests
 *
 * A Renderer normally writes its vertices into memory shared with the GPU
 * (renderer.c). Here it is pointed at an ordinary array that the CALLER
 * owns instead, with no window and no GPU device, so that a test program
 * can call drawing code and then look at what it drew. This file also holds
 * the small read-only questions such a test asks: the box around some
 * vertices, the size of a draw run, the texture a run used. The functions
 * are declared at the end of renderer.h, where the mode is described. At
 * the end, the four questions a game's own GPU pass asks (renderer_gpu,
 * renderer_frame_commands, renderer_scene_width, renderer_is_collecting),
 * so that it never reads the Renderer's fields itself.
 *
 * Nothing here allocates: the vertex array is BORROWED from the caller, and
 * the Renderer struct is the caller's too.
 * ============================================================================= */

#include "render/renderer.h"
#include "render/sdffont.h"

#include <string.h>   /* memset */

void renderer_begin_collect(Renderer *r, Vertex *buffer, Uint32 capacity)
{
    /* Every field zero: no GPU device, no window, no GPU objects, nothing
     * drawn, the normal style. 'sizeof *r' is the size of the struct that
     * 'r' points to (not of the pointer). */
    memset(r, 0, sizeof *r);
    r->collecting = true;
    if (buffer == NULL || capacity == 0) {
        return;   /* 'vertices' stays NULL: drawing does nothing, as outside a frame */
    }
    /* From here on r->vertices points at the caller's array, where a real
     * frame has it pointing into the mapped GPU buffer. The drawing
     * functions cannot tell the difference. */
    r->vertices        = buffer;
    r->vertex_capacity = SDL_min(capacity, (Uint32)RENDERER_MAX_VERTICES);
    r->scale           = 1.0f;   /* 1 = as drawn (a zero would shrink every shape to a point) */
    sdffont_renderer_init(r);    /* the real font, as two test textures (the last two): its words can be collected too */
}

const Vertex *renderer_collected(const Renderer *r, Uint32 *count)
{
    const bool has = r->collecting && r->vertices != NULL;
    if (count != NULL) {
        *count = has ? r->vertex_count : 0;
    }
    /* Returning a 'Vertex *' as 'const Vertex *' is always allowed: it
     * promises the reader will not write through the pointer. */
    return has ? r->vertices : NULL;
}

bool renderer_vertex_bounds(const Renderer *r, Uint32 first, Uint32 count, Vec2 *out_min, Vec2 *out_max)
{
    *out_min = vec2(0.0f, 0.0f);
    *out_max = vec2(0.0f, 0.0f);
    if (r->vertices == NULL || first >= r->vertex_count || count == 0) {
        return false;
    }
    /* Cut the range at the end of the batch. Written as a comparison with
     * what is left, since 'first + count' could wrap round past 2^32. */
    const Uint32 left = r->vertex_count - first;
    const Uint32 n    = count < left ? count : left;
    const Vertex *v   = &r->vertices[first];   /* the address of the range's first vertex */
    Vec2 lo = vec2(v[0].x, v[0].y), hi = lo;
    for (Uint32 i = 1; i < n; i++) {
        lo.x = SDL_min(lo.x, v[i].x);
        lo.y = SDL_min(lo.y, v[i].y);
        hi.x = SDL_max(hi.x, v[i].x);
        hi.y = SDL_max(hi.y, v[i].y);
    }
    *out_min = lo;
    *out_max = hi;
    return true;
}

Uint32 renderer_run_first(const Renderer *r, Uint32 run)
{
    return run < r->run_count ? r->runs[run].first : 0;
}

Uint32 renderer_run_vertices(const Renderer *r, Uint32 run)
{
    if (run >= r->run_count) {
        return 0;
    }
    /* A run ends where the next one begins, or at the end of the batch. */
    const Uint32 end = (run + 1 < r->run_count) ? r->runs[run + 1].first : r->vertex_count;
    return end - r->runs[run].first;
}

bool renderer_run_uses(const Renderer *r, Uint32 run, const Texture *tex)
{
    if (run >= r->run_count) {
        return false;
    }
    if (tex == NULL) {
        /* Flat shapes: the white texture (NULL in a collecting renderer). */
        return r->runs[run].texture == r->white.gpu_texture;
    }
    return tex->gpu_texture != NULL && r->runs[run].texture == tex->gpu_texture;
}

Texture renderer_test_texture(Uint32 index, int width, int height)
{
    /* Static: these few ints live for the whole program, so their addresses
     * stay valid and distinct. They are never read or written: only the
     * ADDRESSES are used, as stand-ins for GPU textures. The cast goes
     * through 'void *' because the two pointer types are unrelated. */
    static int stand_ins[RENDERER_TEST_TEXTURES];
    return (Texture){
        .gpu_texture = (SDL_GPUTexture *)(void *)&stand_ins[index % RENDERER_TEST_TEXTURES],
        .width       = width,
        .height      = height,
    };
}

/* ---- For a game's own GPU pass (renderer.h) -------------------------------- */

SDL_GPUDevice *renderer_gpu(const Renderer *r)
{
    return r != NULL && !r->collecting ? r->gpu : NULL;
}

SDL_GPUCommandBuffer *renderer_frame_commands(const Renderer *r)
{
    /* r->cmd is set by renderer_begin_frame and cleared by renderer_end_frame. */
    return r != NULL && !r->collecting ? r->cmd : NULL;
}

Uint32 renderer_scene_width(const Renderer *r)
{
    return r != NULL ? r->scene_width : 0;
}

bool renderer_is_collecting(const Renderer *r)
{
    return r != NULL && r->collecting;
}
