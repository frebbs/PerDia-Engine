/* =============================================================================
 * render3d/depth3d_model.c: textured models (see depth3d_model.h)
 *
 * A model's vertices and vertex numbers go to GPU buffers once (its
 * material's pictures: depth3d_model_material.c). Each frame
 * depth3_model_draw appends an entry to the pass's list (a fixed array: the
 * model, the material, whether it casts, whether it is cut out, the sphere
 * round the copy, and the numbers the shaders are given). depth3_end then
 * asks the culling in which passes each entry may be drawn
 * (depth3_model_prepare) and draws them, ONE DRAW EACH: kind by kind
 * (still, bending, morphing), the opaque copies of a kind then its cut-out
 * ones, each run in the order the copies were added; the copy's place and
 * tint are a small uniform block pushed before its draw, its material's
 * numbers another, its material's pictures are bound when they differ from
 * the last entry's.
 *
 * The shaders: engine_depth3d_model.vert and .frag (or _cut.frag) in the
 * main pass, engine_shadow3d_model.vert (with the pass's empty shadow
 * fragment shader, or engine_shadow3d_model_cut.frag) into the sun's and
 * the lamps' shadow maps. Copies that bend (depth3d_model_skin.c) or morph
 * (depth3d_model_morph.c) share the list and the fragment shaders, each
 * kind drawn by its own vertex shader (the pipelines:
 * depth3d_model_pipes.c).
 * ============================================================================= */
#include "render3d/depth3d_model_internal.h"
#include "render3d/depth3d_lamp_shadow_internal.h"   /* depth3_lamp_shadow_bind: the lamps' shadows on models */
#include "render3d/depth3d_probes_internal.h"        /* depth3_probes_bind_buffer: the probes on models */
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */


/* ---- Pure arithmetic --------------------------------------------------------- */

Uint8 depth3_model_lean_byte(float lean)
{
    return (Uint8)(128.0f + SDL_clamp(lean, -1.0f, 1.0f) * 127.0f + 0.5f);
}

static Vec3 vertex_point(const Depth3ModelVertex *v) { return vec3(v->x, v->y, v->z); }
static Vec3 vertex_normal(const Depth3ModelVertex *v) { return vec3(v->nx, v->ny, v->nz); }

/* The angle of the triangle at corner 'p' (between its edges to 'q' and 'r'), radians. */
static float corner_angle(Vec3 p, Vec3 q, Vec3 r)
{
    const Vec3 a = vec3_normalise(vec3_sub(q, p), vec3(0.0f, 0.0f, 0.0f)), b = vec3_normalise(vec3_sub(r, p), vec3(0.0f, 0.0f, 0.0f));
    return SDL_acosf(SDL_clamp(vec3_dot(a, b), -1.0f, 1.0f));
}

/* One triangle's share of its corners' tangents: its tangent (the way u
 * grows across it), made square to each corner's normal and length 1, times
 * the triangle's angle at that corner (MikkTSpace's weighting: a fan of
 * thin triangles round a vertex counts as much as one wide one), added to
 * the corner's tx, ty, tz; and to its tw, plus or minus the same weight:
 * the side v grows there. */
static void add_triangle_tangent(Depth3ModelVertex *a, Depth3ModelVertex *b, Depth3ModelVertex *c)
{
    const Vec3 e1 = vec3_sub(vertex_point(b), vertex_point(a)), e2 = vec3_sub(vertex_point(c), vertex_point(a));
    const float du1 = b->u - a->u, dv1 = b->v - a->v, du2 = c->u - a->u, dv2 = c->v - a->v;
    const float det = du1 * dv2 - du2 * dv1;
    const float area = vec3_length(vec3_cross(e1, e2));
    if (SDL_fabsf(det) < 1e-12f || area < 1e-12f) return;   /* no area in the picture, or none in space */
    /* Solving e1 = T du1 + B dv1, e2 = T du2 + B dv2 for T and B: */
    const Vec3 t = vec3_scale(vec3_sub(vec3_scale(e1, dv2), vec3_scale(e2, dv1)), 1.0f / det);
    const Vec3 bt = vec3_scale(vec3_sub(vec3_scale(e2, du1), vec3_scale(e1, du2)), 1.0f / det);
    Depth3ModelVertex *corner[3] = { a, b, c };
    const Vec3 at[3] = { vertex_point(a), vertex_point(b), vertex_point(c) };
    for (int i = 0; i < 3; i++) {
        Depth3ModelVertex *v = corner[i];
        const Vec3 n = vertex_normal(v);
        const Vec3 flat = vec3_normalise(vec3_sub(t, vec3_scale(n, vec3_dot(n, t))), vec3(0.0f, 0.0f, 0.0f));
        const float weight = corner_angle(at[i], at[(i + 1) % 3], at[(i + 2) % 3]);
        v->tx += flat.x * weight; v->ty += flat.y * weight; v->tz += flat.z * weight;
        v->tw += vec3_dot(vec3_cross(n, t), bt) < 0.0f ? -weight : weight;
    }
}

void depth3_model_tangents(Depth3ModelVertex *vertices, Uint32 vertex_count, const Uint32 *indices, Uint32 index_count)
{
    if (vertices == NULL || indices == NULL) return;
    for (Uint32 i = 0; i < vertex_count; i++) vertices[i].tx = vertices[i].ty = vertices[i].tz = vertices[i].tw = 0.0f;
    for (Uint32 i = 0; i + 2 < index_count; i += 3) {
        const Uint32 a = indices[i], b = indices[i + 1], c = indices[i + 2];
        if (a >= vertex_count || b >= vertex_count || c >= vertex_count) continue;
        add_triangle_tangent(&vertices[a], &vertices[b], &vertices[c]);
    }
    for (Uint32 i = 0; i < vertex_count; i++) {
        Depth3ModelVertex *v = &vertices[i];
        const Vec3 n = vertex_normal(v), sum = vec3(v->tx, v->ty, v->tz);
        /* Square to the normal (what is left of the sum after its part along n is taken off). */
        const Vec3 flat = vec3_sub(sum, vec3_scale(n, vec3_dot(n, sum)));
        /* No tangent reached it: any direction square to the normal (the axis it leans least along). */
        const Vec3 other = SDL_fabsf(n.x) < 0.9f ? vec3(1.0f, 0.0f, 0.0f) : vec3(0.0f, 1.0f, 0.0f);
        const Vec3 spare = vec3_normalise(vec3_cross(n, other), vec3(1.0f, 0.0f, 0.0f));
        const Vec3 t = vec3_length(flat) > 1e-9f ? vec3_normalise(flat, spare) : spare;
        v->tx = t.x; v->ty = t.y; v->tz = t.z;
        v->tw = v->tw < 0.0f ? -1.0f : 1.0f;
    }
}

Depth3ModelVertex depth3_model_vertex_placed(const Depth3Instance *in, const Depth3ModelVertex *v)
{
    Depth3ModelVertex out = *v;   /* u, v as they were */
    const Vec3 p = vec3_add(in->pos, vec3_add(vec3_add(vec3_scale(in->x, v->x), vec3_scale(in->y, v->y)),
                                              vec3_scale(in->z, v->z)));
    /* The normal: by the cofactor matrix, its sign kept (depth3_instance_vertex_look explains). */
    const Vec3 c0 = vec3_cross(in->y, in->z), c1 = vec3_cross(in->z, in->x), c2 = vec3_cross(in->x, in->y);
    const float sign = vec3_dot(in->x, c0) < 0.0f ? -1.0f : 1.0f;
    const Vec3 n = vec3_scale(vec3_add(vec3_add(vec3_scale(c0, v->nx), vec3_scale(c1, v->ny)), vec3_scale(c2, v->nz)), sign);
    const Vec3 unit = vec3_normalise(n, vertex_normal(v));
    /* The tangent lies in the surface: moved by the basis itself. */
    const Vec3 t = vec3_add(vec3_add(vec3_scale(in->x, v->tx), vec3_scale(in->y, v->ty)), vec3_scale(in->z, v->tz));
    const Vec3 tangent = vec3_normalise(t, vec3(v->tx, v->ty, v->tz));
    out.x = p.x; out.y = p.y; out.z = p.z;
    out.nx = unit.x; out.ny = unit.y; out.nz = unit.z;
    out.tx = tangent.x; out.ty = tangent.y; out.tz = tangent.z;
    out.tw = v->tw * sign;
    return out;
}

/* The sphere round 'm''s vertices: centred in their box, as wide as the farthest. */
static void model_sphere(Depth3Model *m, const Depth3ModelVertex *vertices, Uint32 n)
{
    Vec3 lo = vertex_point(&vertices[0]), hi = lo;
    for (Uint32 i = 1; i < n; i++) {
        const Vec3 p = vertex_point(&vertices[i]);
        lo = vec3(SDL_min(lo.x, p.x), SDL_min(lo.y, p.y), SDL_min(lo.z, p.z));
        hi = vec3(SDL_max(hi.x, p.x), SDL_max(hi.y, p.y), SDL_max(hi.z, p.z));
    }
    m->centre = vec3_scale(vec3_add(lo, hi), 0.5f);
    float far2 = 0.0f;
    for (Uint32 i = 0; i < n; i++) {
        const Vec3 to = vec3_sub(vertex_point(&vertices[i]), m->centre);
        far2 = SDL_max(far2, vec3_dot(to, to));
    }
    m->radius = SDL_sqrtf(far2) * 1.0001f + 1e-6f;   /* a hair wider: rounding never cuts a vertex */
}

float depth3_model_bounds(const Depth3Model *m, const Depth3Instance *in, Vec3 *centre)
{
    return depth3_sphere_placed(m->centre, m->radius, in->pos, in->x, in->y, in->z, centre);
}

/* ---- Set-up --------------------------------------------------------------------- */

void depth3_model_shutdown(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p != NULL && d->gpu != NULL) {
        depth3_model_pipes_release(d, false);
        depth3_model_material_shutdown(d);
    }
    SDL_free(p);   /* SDL_free(NULL) is safe */
    d->model = NULL;
    d->model_count = 0;
}

bool depth3_model_enable(Depth3 *d)
{
    if (d->model != NULL) return true;
    d->model = SDL_calloc(1, sizeof *d->model);   /* once: freed by depth3_model_shutdown */
    if (d->model == NULL) return false;
    d->model->wanted[DEPTH3_MODEL_STILL][0] = true;   /* the still, opaque copies' pipeline: made now */
    const bool pictures = depth3_model_material_enable(d);
    if (pictures) depth3_model_pipes_lit(d);
    if (!pictures || d->model->lit[DEPTH3_MODEL_STILL][0] == NULL) {
        SDL_Log("depth3: the models' set-up failed: %s", SDL_GetError());
        depth3_model_shutdown(d);
        return false;
    }
    return true;
}

/* ---- Models ----------------------------------------------------------------------- */

/* True when a vertex's colour is not 0: the model's colours are drawn (none: white). */
static bool any_colour(const Depth3ModelVertex *vertices, Uint32 n)
{
    for (Uint32 i = 0; i < n; i++) {
        const Uint8 *c = vertices[i].colour;
        if ((c[0] | c[1] | c[2] | c[3]) != 0) return true;
    }
    return false;
}

static bool model_arguments_ok(const Depth3ModelVertex *vertices, Uint32 vertex_count, const Uint32 *indices, Uint32 index_count)
{
    if (vertices == NULL || indices == NULL) return false;
    if (vertex_count < 3 || vertex_count > DEPTH3_MODEL_MAX_VERTICES) return false;
    if (index_count < 3 || index_count % 3 != 0 || index_count > DEPTH3_MODEL_MAX_INDICES) return false;
    for (Uint32 i = 0; i < index_count; i++) {
        if (indices[i] >= vertex_count) return false;
    }
    return true;
}

bool depth3_model_init(Depth3Model *m, Depth3 *d, const Depth3ModelVertex *vertices, Uint32 vertex_count,
                       const Uint32 *indices, Uint32 index_count)
{
    SDL_memset(m, 0, sizeof *m);
    if (d == NULL || !model_arguments_ok(vertices, vertex_count, indices, index_count)) {
        SDL_Log("depth3: a model needs 3 to %d vertices and whole triangles of numbers below their count (3 to %d)",
                DEPTH3_MODEL_MAX_VERTICES, DEPTH3_MODEL_MAX_INDICES);
        return false;
    }
    const Uint32 vertex_bytes = vertex_count * (Uint32)sizeof *vertices, index_bytes = index_count * (Uint32)sizeof *indices;
    m->vertices = SDL_malloc(vertex_bytes);
    m->indices = SDL_malloc(index_bytes);
    if (m->vertices == NULL || m->indices == NULL) {
        depth3_model_release(m);
        return false;
    }
    SDL_memcpy(m->vertices, vertices, vertex_bytes);
    SDL_memcpy(m->indices, indices, index_bytes);
    m->vertex_count = vertex_count;
    m->index_count = index_count;
    model_sphere(m, vertices, vertex_count);
    m->coloured = any_colour(vertices, vertex_count);
    if (d->collecting || d->gpu == NULL) return true;   /* headless: the CPU copies are the model */
    if (!depth3_model_enable(d)) {
        depth3_model_release(m);
        return false;
    }
    const SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = vertex_bytes };
    const SDL_GPUBufferCreateInfo ib = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = index_bytes };
    m->gpu = d->gpu;
    m->buffer = gpu_create_buffer(d->gpu, &vb, "model.vertices");
    m->index_buffer = gpu_create_buffer(d->gpu, &ib, "model.indices");
    /* Not cycled: nothing has drawn from the new buffers yet. */
    if (m->buffer == NULL || m->index_buffer == NULL ||
        !depth3_upload_buffer(d, m->buffer, 0, vertices, vertex_bytes, false) ||
        !depth3_upload_buffer(d, m->index_buffer, 0, indices, index_bytes, false)) {
        SDL_Log("depth3: a model of %u vertices could not go to the GPU: %s", (unsigned)vertex_count, SDL_GetError());
        depth3_model_release(m);
        return false;
    }
    return true;
}

bool depth3_model_refill(Depth3Model *m, Depth3 *d, const Depth3ModelVertex *vertices)
{
    if (m == NULL || d == NULL || vertices == NULL || m->vertices == NULL || m->vertex_count == 0) {
        SDL_Log("depth3: a model's refill needs a model and its vertices");
        return false;
    }
    if (m->buffer != NULL && m->gpu != d->gpu) {
        SDL_Log("depth3: a model is refilled through the pass it was made on");
        return false;
    }
    const Uint32 bytes = m->vertex_count * (Uint32)sizeof *vertices;
    SDL_memcpy(m->vertices, vertices, bytes);
    model_sphere(m, vertices, m->vertex_count);
    m->coloured = any_colour(vertices, m->vertex_count);
    /* Cycled: a frame still on the GPU may be drawing the old vertices. */
    if (m->buffer != NULL && !depth3_upload_buffer(d, m->buffer, 0, vertices, bytes, true)) {
        SDL_Log("depth3: a model's refill could not go to the GPU: %s", SDL_GetError());
        return false;
    }
    return true;
}

void depth3_model_release(Depth3Model *m)
{
    if (m->gpu != NULL) {
        if (m->buffer != NULL) gpu_release_buffer(m->gpu, m->buffer);   /* freed when the GPU is done with it */
        if (m->index_buffer != NULL) gpu_release_buffer(m->gpu, m->index_buffer);
    }
    SDL_free(m->vertices);
    SDL_free(m->indices);
    SDL_memset(m, 0, sizeof *m);
}

/* ---- Each frame ------------------------------------------------------------------- */

/* The copy's triangles into a collecting pass's array, as plain vertices: all or none. */
static void collect_model(Depth3 *d, const Depth3Model *m, const Depth3Instance *in)
{
    if (d->vertices == NULL || m->vertices == NULL || d->count + m->index_count > d->capacity) {
        d->dropped += m->index_count;
        return;
    }
    for (Uint32 i = 0; i < m->index_count; i++) {
        const Depth3ModelVertex v = depth3_model_vertex_placed(in, &m->vertices[m->indices[i]]);
        Depth3Vertex out;
        SDL_memset(&out, 0, sizeof out);   /* no glow, the plain pattern, solid */
        out.x = v.x; out.y = v.y; out.z = v.z;
        out.nx = v.nx; out.ny = v.ny; out.nz = v.nz;
        out.r = in->tint.r; out.g = in->tint.g; out.b = in->tint.b;
        d->vertices[d->count++] = out;
    }
}

static void set4(float *out, Vec3 v, float w)
{
    out[0] = v.x; out[1] = v.y; out[2] = v.z; out[3] = w;
}

bool depth3_model_list_add(Depth3 *d, const Depth3Model *m, const Depth3Material *mat, const Depth3ModelShape *shape,
                           const Depth3Instance *in, const float sphere[4])
{
    if (d->model == NULL || d->model_count >= DEPTH3_MAX_MODEL_DRAWS) {
        d->instances_dropped++;
        return false;
    }
    Depth3ModelItem *item = &d->model->items[d->model_count++];
    item->model = m;
    item->material = mat;
    item->skin = shape->skin;
    item->morph = shape->morph;
    item->casts = d->cast_end == UINT32_MAX ? 1u : 0u;   /* no depth3_end_casters yet: it casts */
    item->cut = depth3_material_cuts(mat) ? 1u : 0u;
    Depth3ModelKind kind = DEPTH3_MODEL_STILL;
    if (shape->morph != NULL) kind = DEPTH3_MODEL_MORPHED;
    else if (shape->skin != NULL) kind = DEPTH3_MODEL_BENT;
    if (item->cut != 0u) d->model->wanted[kind][1] = true;   /* its pipeline made before the frame's passes (prepare) */
    item->passes = 0u;
    SDL_memcpy(item->sphere, sphere, sizeof item->sphere);
    item->glow = in->glow;
    set4(item->place.pos, in->pos, 0.0f);
    set4(item->place.x, in->x, 0.0f);
    set4(item->place.y, in->y, 0.0f);
    set4(item->place.z, in->z, 0.0f);
    set4(item->place.tint, vec3(in->tint.r, in->tint.g, in->tint.b), m->coloured ? 1.0f : 0.0f);
    const Depth3ModelMorph *mo = shape->morph;
    set4(item->place.pose, vec3(shape->pose_row, mo != NULL ? shape->weights_row : 0.0f, mo != NULL ? (float)mo->targets : 0.0f),
         mo != NULL ? (float)mo->vertex_count : 0.0f);
    return true;
}

void depth3_model_draw(Depth3 *d, const Depth3Model *m, const Depth3Material *mat, const Depth3Instance *in)
{
    if (!d->in_frame || m == NULL || mat == NULL || m->index_count == 0 || mat->size == 0) {
        d->instances_dropped++;
        return;
    }
    if (d->collecting) {
        collect_model(d, m, in);
        return;
    }
    if (m->buffer == NULL || mat->colour == NULL || mat->gpu != m->gpu) {
        d->instances_dropped++;
        return;
    }
    Vec3 centre;
    const float radius = depth3_model_bounds(m, in, &centre);
    const float sphere[4] = { centre.x, centre.y, centre.z, radius };
    const Depth3ModelShape still = { NULL, -1.0f, NULL, 0.0f };
    (void)depth3_model_list_add(d, m, mat, &still, in, sphere);
}

void depth3_model_prepare(Depth3 *d)
{
    struct Depth3ModelPass *p = d->model;
    if (p == NULL || d->model_count == 0) return;
    depth3_model_pipes_lit(d);   /* a cut-out material drawn for the first time: its pipeline, before any pass */
    const bool skip = (d->cull.skip & RENDERER_SKIP_MESHES) != 0;   /* the benchmark's "meshes": models with them */
    Uint32 in_main = 0, in_shadow = 0;
    for (Uint32 i = 0; i < d->model_count; i++) {
        Depth3ModelItem *it = &p->items[i];
        const Vec3 centre = vec3(it->sphere[0], it->sphere[1], it->sphere[2]);
        it->passes = skip ? 0u : depth3_cull_sphere(&d->cull, centre, it->sphere[3], it->casts != 0);
        if ((it->passes & 1u) != 0) in_main++;
        for (int c = 1; c < DEPTH3_CULL_PASSES; c++) {
            if ((it->passes & (1u << c)) != 0) in_shadow++;
        }
    }
    d->cull.counts.instances += d->model_count;   /* counted with the mesh copies: the overlay's and the benchmark's */
    d->cull.counts.instances_main += in_main;
    d->cull.counts.instances_shadow += in_shadow;
}

/* Binds the item's buffers (its model's; its weights' when it bends; for
 * a morphing copy that does not bend, its model's own vertices again in
 * slot 1, on purpose: the pipeline reads a slot 1, and the shader skins
 * nothing with its pose row -1, so any buffer of 8 bytes a vertex or more
 * will do, and no buffer of zeros is kept for it) and, for a morphing
 * copy, its storage buffers (the rows, then its deltas); then draws its
 * triangles once. */
static void draw_model(SDL_GPURenderPass *pass, const Depth3ModelItem *it, const Depth3Model **bound, SDL_GPUBuffer *rows)
{
    const Depth3Model *m = it->model;
    const Depth3ModelKind kind = depth3_model_kind(it);
    if (*bound != m || kind != DEPTH3_MODEL_STILL) {
        const SDL_GPUBufferBinding vertices[2] = {
            { .buffer = m->buffer, .offset = 0 },
            { .buffer = it->skin != NULL ? it->skin->buffer : m->buffer, .offset = 0 },
        };
        const SDL_GPUBufferBinding numbers = { .buffer = m->index_buffer, .offset = 0 };
        SDL_BindGPUVertexBuffers(pass, 0, vertices, kind != DEPTH3_MODEL_STILL ? 2u : 1u);
        SDL_BindGPUIndexBuffer(pass, &numbers, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        *bound = kind != DEPTH3_MODEL_STILL ? NULL : m;   /* a bending or morphing copy's buffers are its own: bound again next time */
    }
    if (kind == DEPTH3_MODEL_MORPHED) {
        SDL_GPUBuffer *storage[2] = { rows, it->morph->buffer };
        SDL_BindGPUVertexStorageBuffers(pass, 0, storage, 2);
    }
    SDL_DrawGPUIndexedPrimitives(pass, m->index_count, 1, 0, 0, 0);
}

/* The pipeline for a kind of copy, cut out or not, or NULL when it is not
 * there (or the frame's rows are not, for the bending and morphing ones). */
static SDL_GPUGraphicsPipeline *pipeline_for(const Depth3 *d, Depth3ModelKind kind, bool cut, bool shadow, SDL_GPUBuffer **rows)
{
    *rows = kind != DEPTH3_MODEL_STILL ? depth3_model_skin_rows(d) : NULL;
    if (kind != DEPTH3_MODEL_STILL && *rows == NULL) return NULL;
    return depth3_model_pipe(d, kind, cut, shadow);
}

/* Whether item 'it' is one of a run: drawn in the passes 'bit' names, of kind 'kind', cut out or not. */
static bool in_run(const Depth3ModelItem *it, Uint32 bit, Depth3ModelKind kind, bool cut)
{
    return (it->passes & bit) != 0 && it->model != NULL && it->material != NULL && depth3_model_kind(it) == kind &&
           (it->cut != 0u) == cut;
}

/* Shadow map 'cascade' (the lamps' faces: DEPTH3_SHADOW_CASCADES): one kind of casting copy, opaque or cut out. A
 * cut-out copy's colour picture and Material block go to engine_shadow3d_model_cut.frag (sampler 0, block 0). */
static void draw_shadow_run(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix, int cascade,
                            Depth3ModelKind kind, bool cut)
{
    const struct Depth3ModelPass *p = d->model;
    SDL_GPUBuffer *rows = NULL;
    SDL_GPUGraphicsPipeline *pipeline = pipeline_for(d, kind, cut, true, &rows);
    if (pipeline == NULL) return;
    const bool cuts = cut && pipeline != depth3_model_pipe(d, kind, false, true);   /* (the opaque one standing in: no cut) */
    const Uint32 bit = 1u << (1 + cascade);
    const Depth3Model *bound = NULL;
    const Depth3Material *material = NULL;
    bool begun = false;
    for (Uint32 i = 0; i < d->model_count; i++) {
        const Depth3ModelItem *it = &p->items[i];
        if (!in_run(it, bit, kind, cut)) continue;
        if (!begun) {   /* the pipeline only when something is drawn */
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            SDL_PushGPUVertexUniformData(cmd, 0, sun_matrix, 16 * sizeof(float));
            if (kind == DEPTH3_MODEL_BENT) SDL_BindGPUVertexStorageBuffers(pass, 0, &rows, 1);
            begun = true;
        }
        if (cuts) {
            if (material != it->material) depth3_material_bind(d, pass, it->material, 0, true);
            material = it->material;
            Depth3ModelMaterialUniforms mu;
            depth3_material_uniforms(it->material, it->glow, &mu);
            SDL_PushGPUFragmentUniformData(cmd, 0, &mu, sizeof mu);
        }
        SDL_PushGPUVertexUniformData(cmd, 1, &it->place, sizeof it->place);
        draw_model(pass, it, &bound, rows);
    }
}

void depth3_model_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix,
                              int cascade)
{
    if (d->model == NULL || d->model_count == 0) return;
    for (int k = 0; k < DEPTH3_MODEL_KINDS; k++) {
        for (int c = 0; c < 2; c++) draw_shadow_run(d, pass, cmd, sun_matrix, cascade, (Depth3ModelKind)k, c != 0);
    }
}

/* The main pass's samplers that are the same for every copy: the shadow map (0), the sky's cube (4), the lamps'
 * atlas (5, with its records: engine_lit3d.glsl's LIT3D_ bindings in engine_depth3d_model_shade.glsl). */
static void bind_scene(Depth3 *d, SDL_GPURenderPass *pass)
{
    const SDL_GPUTextureSamplerBinding shadow = { .texture = d->shadow_map, .sampler = d->shadow_sampler };
    const SDL_GPUTextureSamplerBinding cube = { .texture = depth3_reflect_bound(d), .sampler = d->sky_cube_sampler };
    SDL_BindGPUFragmentSamplers(pass, 0, &shadow, 1);
    SDL_BindGPUFragmentSamplers(pass, 4, &cube, 1);
    depth3_lights_bind(d, pass);            /* the light lists: storage buffers 0 and 1, after the six samplers */
    depth3_lamp_shadow_bind(d, pass, 5);    /* sampler 5 and storage buffer 2: the lamps' shadows */
    depth3_probes_bind_buffer(d, pass, 3);  /* storage buffer 3: the irradiance probes (depth3d_probes.c) */
}

/* The main pass: one kind of copy, opaque or cut out. */
static void draw_lit_run(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                         const Depth3FragmentUniforms *fu, Depth3ModelKind kind, bool cut)
{
    const struct Depth3ModelPass *p = d->model;
    SDL_GPUBuffer *rows = NULL;
    SDL_GPUGraphicsPipeline *pipeline = pipeline_for(d, kind, cut, false, &rows);
    if (pipeline == NULL) return;
    const Depth3Model *bound = NULL;
    const Depth3Material *material = NULL;
    bool begun = false;
    for (Uint32 i = 0; i < d->model_count; i++) {
        const Depth3ModelItem *it = &p->items[i];
        if (!in_run(it, 1u, kind, cut)) continue;
        if (!begun) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            bind_scene(d, pass);
            if (kind == DEPTH3_MODEL_BENT) SDL_BindGPUVertexStorageBuffers(pass, 0, &rows, 1);
            SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
            SDL_PushGPUFragmentUniformData(cmd, 0, fu, sizeof *fu);
            begun = true;
        }
        if (material != it->material) {
            material = it->material;
            depth3_material_bind(d, pass, material, 1, false);   /* samplers 1, 2, 3: colour, finish, light */
        }
        Depth3ModelMaterialUniforms mu;
        depth3_material_uniforms(material, it->glow, &mu);
        SDL_PushGPUVertexUniformData(cmd, 1, &it->place, sizeof it->place);
        SDL_PushGPUFragmentUniformData(cmd, 1, &mu, sizeof mu);
        draw_model(pass, it, &bound, rows);
    }
}

void depth3_model_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                           const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu)
{
    if (d->model == NULL || d->model_count == 0) return;
    for (int k = 0; k < DEPTH3_MODEL_KINDS; k++) {
        for (int c = 0; c < 2; c++) draw_lit_run(d, pass, cmd, vu, fu, (Depth3ModelKind)k, c != 0);
    }
}
