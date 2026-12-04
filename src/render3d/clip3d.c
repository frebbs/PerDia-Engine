/* =============================================================================
 * render3d/clip3d.c: clipping at the near plane (see clip3d.h)
 *
 * All the cutting is done on points DESCRIBED FROM THE CAMERA (View3Point:
 * right, up, ahead), because there the near plane is simply "ahead == near":
 * a point is in front if its 'ahead' is at least that, and the place where
 * an edge crosses the plane is found from the two 'ahead' values alone.
 *
 * The crossing: going from a corner IN front to one OUT behind, 'ahead'
 * falls steadily from in.ahead to out.ahead. It equals 'near' at the share
 *     t = (in.ahead - near) / (in.ahead - out.ahead)        (0..1)
 * of the way, and everything else about the point (right, up, texture
 * coordinates) is blended by the same share. The cut is always worked out
 * from the corner in front towards the one behind, whichever way round the
 * caller named them, so two triangles sharing an edge get the very same cut
 * point and no crack shows between them.
 *
 * Everything lives in small arrays on the stack: no allocation.
 * ============================================================================= */

#include "render3d/clip3d.h"

#include <SDL3/SDL.h>

/* The point where the edge from 'in' (in front) to 'out' (behind) meets the
 * near plane. Structs are passed and returned BY VALUE: the caller's own
 * corners are not changed. */
static Clip3Vertex cut(Clip3Vertex in, Clip3Vertex out, float near)
{
    const float t = (in.at.ahead - near) / (in.at.ahead - out.at.ahead);   /* never 0 / 0: in.ahead >= near > out.ahead */
    return (Clip3Vertex){
        .at = { lerpf(in.at.right, out.at.right, t), lerpf(in.at.up, out.at.up, t), near },   /* exactly on the plane */
        .uv = { lerpf(in.uv.x, out.uv.x, t), lerpf(in.uv.y, out.uv.y, t) },
    };
}

/* Clips a triangle whose corners are already described from the camera.
 * Each edge in turn (0-1, 1-2, 2-0): its first corner is kept if it is in
 * front, and if the edge crosses the plane the crossing is added. Going
 * round the three edges this way lists the clipped shape's corners in
 * order (the Sutherland-Hodgman method, for one plane). 'in' is only read;
 * 'out' is the caller's array, filled from its start. */
static int clip_camera_triangle(float near, const Clip3Vertex in[3], Clip3Vertex out[CLIP3_MAX_VERTICES])
{
    /* How many corners come out, by the number f of corners in front: f = 0
     * gives 0; f = 3 gives the 3 kept; f = 1 gives the one kept and the two
     * crossings of its edges, 3; f = 2 gives the two kept and two crossings,
     * 4. So n never passes CLIP3_MAX_VERTICES (4), with no room to spare.
     * clang-tidy follows each 'if' on its own and cannot see this, hence the
     * NOLINT (the project's rule: a deliberate exception names its reason). */
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const Clip3Vertex cur = in[i], next = in[(i + 1) % 3];
        const bool cur_front = cur.at.ahead >= near, next_front = next.at.ahead >= near;
        /* NOLINTBEGIN(clang-analyzer-security.ArrayBound): at most 4, see above */
        if (cur_front) out[n++] = cur;
        if (cur_front && !next_front) out[n++] = cut(cur, next, near);
        if (!cur_front && next_front) out[n++] = cut(next, cur, near);
        /* NOLINTEND(clang-analyzer-security.ArrayBound) */
    }
    return n;
}

/* Clips a segment whose ends are already described from the camera, in
 * place: '*a' and '*b' are the caller's variables. False if all behind. */
static bool clip_camera_segment(float near, View3Point *a, View3Point *b)
{
    const bool a_front = a->ahead >= near, b_front = b->ahead >= near;
    if (!a_front && !b_front) return false;
    const Clip3Vertex va = { .at = *a }, vb = { .at = *b };   /* the texture coordinates are not used: left zero */
    if (!a_front) *a = cut(vb, va, near).at;
    if (!b_front) *b = cut(va, vb, near).at;
    return true;
}

Vec2 view3_project_camera(const View3 *v, View3Point c)
{
    /* The same sums as view3_project, so a point in front lands on the very
     * same spot. The screen's y grows DOWNWARDS, so "up" is subtracted. */
    const float k = view3_scale(v, c.ahead);
    return vec2(v->centre.x + c.right * k, v->centre.y - c.up * k);
}

bool view3_clip_segment(const View3 *v, Vec3 a, Vec3 b, View3Point *out_a, View3Point *out_b)
{
    View3Point ca = view3_from_camera(v, a), cb = view3_from_camera(v, b);
    if (!clip_camera_segment(v->near, &ca, &cb)) return false;
    *out_a = ca;
    *out_b = cb;
    return true;
}

bool view3_clip_segment_world(const View3 *v, Vec3 *a, Vec3 *b)
{
    const float da = view3_depth(v, *a), db = view3_depth(v, *b);
    const bool a_front = da >= v->near, b_front = db >= v->near;
    if (!a_front && !b_front) return false;
    /* Copies of both ends first: after '*a' is moved, the cut of '*b' must
     * still be measured from where a was. */
    const Vec3 wa = *a, wb = *b;
    if (!a_front) *a = vec3_lerp(wb, wa, (db - v->near) / (db - da));
    if (!b_front) *b = vec3_lerp(wa, wb, (da - v->near) / (da - db));
    return true;
}

int view3_clip_triangle(const View3 *v, const Vec3 corners[3], const Vec2 uvs[3], Clip3Vertex out[CLIP3_MAX_VERTICES])
{
    Clip3Vertex in[3];
    for (int i = 0; i < 3; i++) {
        in[i].at = view3_from_camera(v, corners[i]);
        in[i].uv = uvs != NULL ? uvs[i] : vec2(0.0f, 0.0f);
    }
    return clip_camera_triangle(v->near, in, out);
}

bool view3_line(Renderer *r, const View3 *v, Vec3 a, Vec3 b, float thickness, Color color)
{
    View3Point ca, cb;
    if (!view3_clip_segment(v, a, b, &ca, &cb)) return false;
    renderer_line(r, view3_project_camera(v, ca), view3_project_camera(v, cb), thickness, color);
    return true;
}

/* Fills a clipped shape of 'n' corners (0, 3 or 4) in one colour: a fan of
 * triangles from its first corner. */
static void fill_clipped(Renderer *r, const View3 *v, const Clip3Vertex *c, int n, Color color)
{
    Vec2 s[CLIP3_MAX_VERTICES];
    for (int i = 0; i < n; i++) s[i] = view3_project_camera(v, c[i].at);
    for (int i = 2; i < n; i++) renderer_triangle(r, s[0], s[i - 1], s[i], color);
}

bool view3_triangle(Renderer *r, const View3 *v, Vec3 a, Vec3 b, Vec3 c, Color color)
{
    const Vec3 corners[3] = { a, b, c };
    Clip3Vertex out[CLIP3_MAX_VERTICES];
    const int n = view3_clip_triangle(v, corners, NULL, out);
    fill_clipped(r, v, out, n, color);
    return n >= 3;
}

bool view3_textured_triangle(Renderer *r, const View3 *v, const Texture *tex, Vec3 a, Vec3 b, Vec3 c,
                             Vec2 ta, Vec2 tb, Vec2 tc, Color tint)
{
    if (tex == NULL || tex->gpu_texture == NULL) return false;
    const Vec3 corners[3] = { a, b, c };
    const Vec2 uvs[3] = { ta, tb, tc };
    Clip3Vertex out[CLIP3_MAX_VERTICES];
    const int n = view3_clip_triangle(v, corners, uvs, out);
    Vec2 s[CLIP3_MAX_VERTICES];
    for (int i = 0; i < n; i++) s[i] = view3_project_camera(v, out[i].at);
    for (int i = 2; i < n; i++) renderer_textured_triangle(r, tex, s[0], s[i - 1], s[i], out[0].uv, out[i - 1].uv, out[i].uv, tint);
    return n >= 3;
}

/* ---- the clipped mesh ---------------------------------------------------- */

static Color shade(Color c, float k)
{
    return (Color){ c.r * k, c.g * k, c.b * k, c.a };
}

/* What the steps of one clipped mesh draw share, so each helper takes one
 * pointer instead of a long list. It lives on mesh3_draw_clipped's stack
 * for the length of the call; 'world' and 'cam' point at that function's
 * arrays (borrowed, like everything else in here). */
typedef struct ClipDraw {
    Renderer         *r;
    const View3      *v;
    const Mesh3Style *style;
    const Vec3       *world;   /* every point placed in the world */
    const View3Point *cam;     /* the same points described from the camera */
    int               np;      /* how many points */
    float             width;   /* the line width for this draw */
} ClipDraw;

/* One line or outline between points 'a' and 'b', shortened if need be. */
static void clipped_edge(const ClipDraw *d, int a, int b, Color color)
{
    View3Point ca = d->cam[a], cb = d->cam[b];
    if (!clip_camera_segment(d->v->near, &ca, &cb)) return;
    renderer_line(d->r, view3_project_camera(d->v, ca), view3_project_camera(d->v, cb), d->width, color);
}

/* One face: its fill (lit as mesh3_draw lights it, from the face's corners
 * in the world, which clipping does not change), cut at the near plane,
 * then its chosen edges. The edge the cut makes gets no outline: it is not
 * an edge of the shape. */
static void clipped_face(const ClipDraw *d, const Mesh3Face *f)
{
    const Mesh3Style *style = d->style;
    float lit = 1.0f;
    if (style->light != NULL) {
        const Vec3 normal = vec3_normalise(vec3_cross(vec3_sub(d->world[f->b], d->world[f->a]), vec3_sub(d->world[f->c], d->world[f->a])), vec3(0.0f, 1.0f, 0.0f));
        lit = style->ambient + (1.0f - style->ambient) * SDL_fabsf(vec3_dot(normal, *style->light));
    }
    Color fill = shade(style->palette[f->fill], style->brightness * lit);
    fill.a = 1.0f;   /* faces are opaque: they hide what is behind them */
    const Clip3Vertex in[3] = { { .at = d->cam[f->a] }, { .at = d->cam[f->b] }, { .at = d->cam[f->c] } };
    Clip3Vertex out[CLIP3_MAX_VERTICES];
    fill_clipped(d->r, d->v, out, clip_camera_triangle(d->v->near, in, out), fill);
    const Color line = shade(style->palette[f->line], style->brightness);
    if (f->edges & MESH3_EDGE_AB) clipped_edge(d, f->a, f->b, line);
    if (f->edges & MESH3_EDGE_BC) clipped_edge(d, f->b, f->c, line);
    if (f->edges & MESH3_EDGE_CA) clipped_edge(d, f->c, f->a, line);
}

/* The faces far to near, as mesh3_draw orders them: by the depth of each
 * face's middle, taken from its corners BEFORE clipping. */
static void clipped_faces(const ClipDraw *d, const Mesh3 *mesh)
{
    const int nf = SDL_min(mesh->face_count, (int)MESH3_MAX_FACES);
    int order[MESH3_MAX_FACES];
    float key[MESH3_MAX_FACES];
    for (int i = 0; i < nf; i++) {
        const Mesh3Face *f = &mesh->faces[i];
        const bool valid = f->a < d->np && f->b < d->np && f->c < d->np;
        const float k = valid ? (d->cam[f->a].ahead + d->cam[f->b].ahead + d->cam[f->c].ahead) : -1.0e30f;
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
        if (f->a >= d->np || f->b >= d->np || f->c >= d->np) continue;
        clipped_face(d, f);
    }
}

void mesh3_draw_clipped(Renderer *r, const View3 *v, const Mesh3 *mesh, Vec3 pos, float scale, float yaw, const Mesh3Style *style)
{
    if (style->palette == NULL) return;   /* no colours yet (mesh3_style_default leaves them to the game): nothing to draw */
    const int np = SDL_min(mesh->point_count, (int)MESH3_MAX_POINTS);
    Vec3       world[MESH3_MAX_POINTS];
    View3Point cam[MESH3_MAX_POINTS];
    const float sy = SDL_sinf(yaw), cy = SDL_cosf(yaw);
    int behind = 0;
    /* Place every point as mesh3_draw does, and count those behind the plane. */
    for (int i = 0; i < np; i++) {
        const Vec3 p = mesh->points[i];
        world[i] = vec3(pos.x + (p.x * cy + p.z * sy) * scale, pos.y + p.y * scale, pos.z + (-p.x * sy + p.z * cy) * scale);
        cam[i] = view3_from_camera(v, world[i]);
        if (cam[i].ahead < v->near) behind++;
    }
    if (behind == 0) {   /* nothing to clip: the older function, so the picture is the same to the last bit */
        mesh3_draw(r, v, mesh, pos, scale, yaw, style);
        return;
    }
    if (behind == np) return;   /* all of it behind */

    ClipDraw d = { .r = r, .v = v, .style = style, .world = world, .cam = cam, .np = np, .width = style->line_width };
    if (style->line_ref_depth > 0.0f) d.width *= SDL_min(1.5f, style->line_ref_depth / SDL_max(cam[0].ahead, 1.0f));

    /* The lines, under the faces; then the faces. */
    for (int i = 0; i < mesh->line_count; i++) {
        const Mesh3Line *l = &mesh->lines[i];
        if (l->a >= np || l->b >= np) continue;
        clipped_edge(&d, l->a, l->b, shade(style->palette[l->color], style->brightness));
    }
    clipped_faces(&d, mesh);
}

/* ---- through a camera that can roll -------------------------------------- */

bool view3r_clip_segment(const View3R *v, Vec3 a, Vec3 b, View3Point *out_a, View3Point *out_b)
{
    View3Point ca = view3r_from_camera(v, a), cb = view3r_from_camera(v, b);
    if (!clip_camera_segment(v->base.near, &ca, &cb)) return false;
    *out_a = ca;
    *out_b = cb;
    return true;
}

int view3r_clip_triangle(const View3R *v, const Vec3 corners[3], const Vec2 uvs[3], Clip3Vertex out[CLIP3_MAX_VERTICES])
{
    Clip3Vertex in[3];
    for (int i = 0; i < 3; i++) {
        in[i].at = view3r_from_camera(v, corners[i]);   /* the only change: described from the rolled camera */
        in[i].uv = uvs != NULL ? uvs[i] : vec2(0.0f, 0.0f);
    }
    return clip_camera_triangle(v->base.near, in, out);
}

bool view3r_line(Renderer *r, const View3R *v, Vec3 a, Vec3 b, float thickness, Color color)
{
    View3Point ca, cb;
    if (!view3r_clip_segment(v, a, b, &ca, &cb)) return false;
    renderer_line(r, view3_project_camera(&v->base, ca), view3_project_camera(&v->base, cb), thickness, color);
    return true;
}

bool view3r_triangle(Renderer *r, const View3R *v, Vec3 a, Vec3 b, Vec3 c, Color color)
{
    const Vec3 corners[3] = { a, b, c };
    Clip3Vertex out[CLIP3_MAX_VERTICES];
    const int n = view3r_clip_triangle(v, corners, NULL, out);
    fill_clipped(r, &v->base, out, n, color);   /* &v->base: the focal length and the middle, which a roll does not change */
    return n >= 3;
}
