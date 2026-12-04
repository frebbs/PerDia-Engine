/* =============================================================================
 * render3d/mesh3d_oriented.c: drawing a 3D vector shape turned by a basis
 * (see mesh3d_oriented.h)
 *
 * The steps are mesh3d.c's: place and project every point, draw the lines,
 * sort the faces far to near, fill and outline each. Two things differ.
 *
 * The camera is reached through a FUNCTION POINTER. The drawing code does
 * not care which kind of camera it has; it needs "project this point" and
 * the eye's place. So each entry point passes a small function that knows
 * its camera's type, and the camera itself as a 'const void *' (a pointer
 * to "something": only that small function turns it back into a View3 or a
 * View3R).
 *
 * A face can be left out when it is turned away from the camera: away from
 * the eye in perspective, against the camera's forward in an orthographic
 * view (where every line of sight runs the same way).
 * Everything lives in small arrays on the stack: no allocation.
 * ============================================================================= */

#include "render3d/mesh3d_oriented.h"

#include <SDL3/SDL.h>

/* "Project p through the camera at 'view'": the shape of both functions
 * below, so one pointer type can hold either. */
typedef bool (*ProjectFn)(const void *view, Vec3 p, Vec2 *screen, float *depth);

static bool project_view3(const void *view, Vec3 p, Vec2 *screen, float *depth)
{
    return view3_project(view, p, screen, depth);   /* a void pointer becomes a 'const View3 *' with no cast in C */
}

static bool project_view3r(const void *view, Vec3 p, Vec2 *screen, float *depth)
{
    return view3r_project(view, p, screen, depth);
}

/* What the culling needs to know of the camera, whichever kind it is. In
 * perspective a face is seen along the line from the eye to it, which is
 * different for every face. An orthographic camera (view3_set_ortho) looks
 * along its 'forward' everywhere: the eye's place then says nothing about
 * which side of a face shows. */
typedef struct Sight {
    Vec3 eye;       /* where the camera is */
    Vec3 forward;   /* the way it looks (length 1) */
    bool ortho;     /* true: orthographic, every face is seen along 'forward' */
} Sight;

/* The points of one mesh, placed and projected: the working arrays the
 * steps share. It lives on the drawing function's stack. */
typedef struct Placed {
    int   np, nf;                       /* points and faces used (capped at the limits) */
    Vec3  world[MESH3_MAX_POINTS];
    Vec2  screen[MESH3_MAX_POINTS];
    float depth[MESH3_MAX_POINTS];
} Placed;

static Color shade(Color c, float k)
{
    return (Color){ c.r * k, c.g * k, c.b * k, c.a };
}

/* Step 1. False if a point is nearer than the near plane, or if the shape
 * has no points at all (nothing to draw, and depth[0], which sets the line
 * width, would never have been written). */
static bool place_points(Placed *pl, const Mesh3 *mesh, Vec3 pos, float scale, const Basis3 *basis, ProjectFn project, const void *view)
{
    pl->np = SDL_min(mesh->point_count, (int)MESH3_MAX_POINTS);
    pl->nf = SDL_min(mesh->face_count, (int)MESH3_MAX_FACES);
    const Vec3 r = basis->right, u = basis->up, f = basis->forward;
    for (int i = 0; i < pl->np; i++) {
        const Vec3 p = mesh->points[i];
        /* The shape's own x along 'right', y along 'up', z along 'forward'. */
        pl->world[i] = vec3(pos.x + (p.x * r.x + p.y * u.x + p.z * f.x) * scale,
                            pos.y + (p.x * r.y + p.y * u.y + p.z * f.y) * scale,
                            pos.z + (p.x * r.z + p.y * u.z + p.z * f.z) * scale);
        if (!project(view, pl->world[i], &pl->screen[i], &pl->depth[i])) return false;
    }
    return pl->np > 0;
}

/* Step 3a. Fills 'order' with the face numbers, far to near: an insertion
 * sort by the depth of each face's middle, as mesh3d.c does. */
static void sort_faces(const Placed *pl, const Mesh3 *mesh, int order[MESH3_MAX_FACES])
{
    float key[MESH3_MAX_FACES];
    for (int i = 0; i < pl->nf; i++) {
        const Mesh3Face *f = &mesh->faces[i];
        const bool ok = f->a < pl->np && f->b < pl->np && f->c < pl->np;
        const float k = ok ? (pl->depth[f->a] + pl->depth[f->b] + pl->depth[f->c]) : -1.0e30f;
        int j = i;
        while (j > 0 && key[j - 1] < k) {   /* larger depth (farther) first */
            key[j] = key[j - 1];
            order[j] = order[j - 1];
            j--;
        }
        key[j] = k;
        order[j] = i;
    }
}

/* Step 3b. One face: left out if culled, else filled and outlined. */
static void draw_face(Renderer *r, const Placed *pl, const Mesh3Face *f, const Sight *sight, float width, const Mesh3OrientedStyle *style)
{
    const Mesh3Style *st = &style->base;
    const Vec3 a = pl->world[f->a];
    /* At right angles to the face; for a clockwise face it points OUT of
     * the shape. Its length does not matter for the culling test. */
    const Vec3 out = vec3_cross(vec3_sub(pl->world[f->b], a), vec3_sub(pl->world[f->c], a));
    /* The way the face is looked at, and out of the face: if those agree
     * (the dot product is not negative) the face shows its back, or its
     * edge. */
    const Vec3 look = sight->ortho ? sight->forward : vec3_sub(a, sight->eye);
    if (style->cull_back && vec3_dot(out, look) >= 0.0f) return;
    float lit = 1.0f;
    if (st->light != NULL) {
        const float d = vec3_dot(vec3_normalise(out, vec3(0.0f, 1.0f, 0.0f)), *st->light);
        lit = st->ambient + (1.0f - st->ambient) * (style->light_one_side ? SDL_max(d, 0.0f) : SDL_fabsf(d));
    }
    const Vec2 sa = pl->screen[f->a], sb = pl->screen[f->b], sc = pl->screen[f->c];
    Color fill = shade(st->palette[f->fill], st->brightness * lit);
    fill.a = 1.0f;   /* faces are opaque: they hide what is behind them */
    renderer_triangle(r, sa, sb, sc, fill);
    const Color line = shade(st->palette[f->line], st->brightness);
    if (f->edges & MESH3_EDGE_AB) renderer_line(r, sa, sb, width, line);
    if (f->edges & MESH3_EDGE_BC) renderer_line(r, sb, sc, width, line);
    if (f->edges & MESH3_EDGE_CA) renderer_line(r, sc, sa, width, line);
}

/* The whole job, for either camera: 'project' and 'view' are the camera,
 * 'sight' its place and facing (for the culling). */
static void draw_oriented(Renderer *r, ProjectFn project, const void *view, const Sight *sight, const Mesh3 *mesh, Vec3 pos, float scale,
                          const Basis3 *basis, const Mesh3OrientedStyle *style)
{
    if (style->base.palette == NULL) return;   /* no colours yet (mesh3_style_default leaves them to the game) */
    Placed pl;
    if (!place_points(&pl, mesh, pos, scale, basis, project, view)) return;
    const Mesh3Style *st = &style->base;
    float width = st->line_width;
    if (st->line_ref_depth > 0.0f) width *= SDL_min(1.5f, st->line_ref_depth / SDL_max(pl.depth[0], 1.0f));

    /* 2. The lines, under the faces. */
    for (int i = 0; i < mesh->line_count; i++) {
        const Mesh3Line *l = &mesh->lines[i];
        if (l->a >= pl.np || l->b >= pl.np) continue;
        renderer_line(r, pl.screen[l->a], pl.screen[l->b], width, shade(st->palette[l->color], st->brightness));
    }

    /* 3. The faces, far to near. */
    int order[MESH3_MAX_FACES];
    sort_faces(&pl, mesh, order);
    for (int n = 0; n < pl.nf; n++) {
        const Mesh3Face *f = &mesh->faces[order[n]];
        if (f->a >= pl.np || f->b >= pl.np || f->c >= pl.np) continue;
        draw_face(r, &pl, f, sight, width, style);
    }
}

void mesh3_draw_oriented(Renderer *r, const View3 *v, const Mesh3 *mesh, Vec3 pos, float scale, const Basis3 *basis,
                         const Mesh3OrientedStyle *style)
{
    const Sight sight = { .eye = v->eye, .forward = view3_forward(v), .ortho = v->ortho > 0.0f };
    draw_oriented(r, project_view3, v, &sight, mesh, pos, scale, basis, style);
}

void mesh3_draw_oriented_roll(Renderer *r, const View3R *v, const Mesh3 *mesh, Vec3 pos, float scale, const Basis3 *basis,
                              const Mesh3OrientedStyle *style)
{
    /* The rolling camera's facing is its basis; 'base' holds the eye and whether the view is orthographic. */
    const Sight sight = { .eye = v->base.eye, .forward = v->basis.forward, .ortho = v->base.ortho > 0.0f };
    draw_oriented(r, project_view3r, v, &sight, mesh, pos, scale, basis, style);
}

Mesh3OrientedStyle mesh3_oriented_style_default(void)
{
    return (Mesh3OrientedStyle){ .base = mesh3_style_default(), .cull_back = false, .light_one_side = false };
}
