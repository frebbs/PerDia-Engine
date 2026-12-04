/* =============================================================================
 * render3d/mesh3d.c: drawing a 3D vector shape (see mesh3d.h)
 *
 * 1. Every point is placed in the world (turned, scaled, moved) and
 *    projected; the depth of each face's middle is noted.
 * 2. The lines are drawn.
 * 3. The faces are sorted far to near (a small insertion sort: a shape has
 *    a few dozen faces at most) and each is filled, then outlined.
 * Everything lives in small arrays on the stack: no allocation.
 * mesh3_cut counts what those arrays' sizes leave out.
 * ============================================================================= */

#include "render3d/mesh3d.h"

#include <SDL3/SDL.h>

static Color shade(Color c, float k)
{
    return (Color){ c.r * k, c.g * k, c.b * k, c.a };
}

int mesh3_cut(const Mesh3 *mesh)
{
    const int np = SDL_min(mesh->point_count, (int)MESH3_MAX_POINTS);
    const int nf = SDL_min(mesh->face_count, (int)MESH3_MAX_FACES);
    int cut = SDL_max(mesh->point_count - np, 0) + SDL_max(mesh->face_count - nf, 0);
    for (int i = 0; i < mesh->line_count; i++) cut += (mesh->lines[i].a >= np || mesh->lines[i].b >= np) ? 1 : 0;
    for (int i = 0; i < nf; i++) {
        const Mesh3Face *f = &mesh->faces[i];
        cut += (f->a >= np || f->b >= np || f->c >= np) ? 1 : 0;
    }
    return cut;
}

void mesh3_draw(Renderer *r, const View3 *v, const Mesh3 *mesh, Vec3 pos, float scale, float yaw, const Mesh3Style *style)
{
    if (style->palette == NULL) return;   /* no colours yet (mesh3_style_default leaves them to the game): nothing to draw */
    const int np = SDL_min(mesh->point_count, (int)MESH3_MAX_POINTS);
    const int nf = SDL_min(mesh->face_count, (int)MESH3_MAX_FACES);
    Vec3  world[MESH3_MAX_POINTS];
    Vec2  screen[MESH3_MAX_POINTS];
    /* The loop below writes every slot it uses before anything reads it; the
     * zeros are for clang-tidy, which cannot see into view3_project (another
     * file) and so cannot tell that a true answer has written the depth. */
    float depth[MESH3_MAX_POINTS] = { 0 };
    const float sy = SDL_sinf(yaw), cy = SDL_cosf(yaw);

    /* 1. Place and project every point. The turn: the shape's own +z (its
     * front) turns to face the yaw, its +x to the yaw's right. */
    for (int i = 0; i < np; i++) {
        const Vec3 p = mesh->points[i];
        world[i] = vec3(pos.x + (p.x * cy + p.z * sy) * scale, pos.y + p.y * scale, pos.z + (-p.x * sy + p.z * cy) * scale);
        if (!view3_project(v, world[i], &screen[i], &depth[i])) return;
    }
    if (np == 0) return;   /* no points, nothing to draw; and depth[0] below was never written */
    const float b = style->brightness;
    float width = style->line_width;
    if (style->line_ref_depth > 0.0f) width *= SDL_min(1.5f, style->line_ref_depth / SDL_max(depth[0], 1.0f));

    /* 2. The lines, under the faces. */
    for (int i = 0; i < mesh->line_count; i++) {
        const Mesh3Line *l = &mesh->lines[i];
        if (l->a >= np || l->b >= np) continue;
        renderer_line(r, screen[l->a], screen[l->b], width, shade(style->palette[l->color], b));
    }

    /* 3. The faces, far to near. 'order' holds face numbers; insertion sort
     * by the depth of each face's middle (the mean of its corners). */
    int order[MESH3_MAX_FACES];
    float key[MESH3_MAX_FACES];
    for (int i = 0; i < nf; i++) {
        const Mesh3Face *f = &mesh->faces[i];
        const float k = (f->a < np && f->b < np && f->c < np) ? (depth[f->a] + depth[f->b] + depth[f->c]) : -1.0e30f;
        int j = i;
        while (j > 0 && key[j - 1] < k) {   /* larger depth (farther) first */
            key[j] = key[j - 1];
            order[j] = order[j - 1];
            j--;
        }
        key[j] = k;
        order[j] = i;
    }
    for (int n = 0; n < nf; n++) {
        const Mesh3Face *f = &mesh->faces[order[n]];
        if (f->a >= np || f->b >= np || f->c >= np) continue;
        float lit = 1.0f;
        if (style->light != NULL) {
            /* The face's normal from two of its edges; which way it points
             * does not matter for a two-sided face, so take its size. */
            const Vec3 normal = vec3_normalise(vec3_cross(vec3_sub(world[f->b], world[f->a]), vec3_sub(world[f->c], world[f->a])), vec3(0.0f, 1.0f, 0.0f));
            const float d = SDL_fabsf(vec3_dot(normal, *style->light));
            lit = style->ambient + (1.0f - style->ambient) * d;
        }
        Color fill = shade(style->palette[f->fill], b * lit);
        fill.a = 1.0f;   /* faces are opaque: they hide what is behind them */
        renderer_triangle(r, screen[f->a], screen[f->b], screen[f->c], fill);
        const Color line = shade(style->palette[f->line], b);
        if (f->edges & MESH3_EDGE_AB) renderer_line(r, screen[f->a], screen[f->b], width, line);
        if (f->edges & MESH3_EDGE_BC) renderer_line(r, screen[f->b], screen[f->c], width, line);
        if (f->edges & MESH3_EDGE_CA) renderer_line(r, screen[f->c], screen[f->a], width, line);
    }
}

/* Length 1: (0.5, 0.8, -0.3), orbit's light, made exactly length 1. A
 * static const lives as long as the program, so a style may keep pointing
 * at it. */
static const Vec3 DEFAULT_LIGHT = { 0.5050763f, 0.8081220f, -0.3030458f };

Mesh3Style mesh3_style_default(void)
{
    return (Mesh3Style){ .palette = NULL, .line_width = 2.0f, .line_ref_depth = 0.0f, .brightness = 1.0f,
                         .light = &DEFAULT_LIGHT, .ambient = 0.4f };
}
