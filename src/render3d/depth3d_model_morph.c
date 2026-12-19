/* =============================================================================
 * render3d/depth3d_model_morph.c: textured models whose shape changes (see
 * depth3d_model_morph.h)
 *
 * A Depth3ModelMorph is the deltas of a model's targets: a storage buffer
 * on the GPU and a CPU copy, both in the layout the header gives. Its
 * copies go in the textured models' list (render3d/depth3d_model.c) with
 * their weights' first row, target count and vertex count in m_pose.y, .z,
 * .w, and are drawn by the morphing pipelines (made in
 * render3d/depth3d_model_pipes.c beside the bending ones).
 *
 * THE WEIGHTS IN THE ROWS. depth3_model_morph_put copies them, padded with
 * zeros to a multiple of 12, through skin3_put_pose: a Skin3Matrix is
 * exactly three rows of four floats, so twelve weights travel as one
 * "matrix" of the rows, weight t in row (first + t / 4), lane t % 4, which
 * is where engine_morph3d.glsl reads it. Nothing is added to the figures'
 * code for it, and the weights share the rows' budget and their one upload
 * a frame. A handle of weights is never drawn as a pose: only
 * depth3_model_draw_morphed takes it.
 *
 * ON A COLLECTING PASS a copy's triangles are morphed, bent and placed on
 * the CPU (depth3_model_vertex_morphed, depth3_model_vertex_skinned,
 * depth3_model_vertex_placed: the shaders' arithmetic, in that order) and
 * written as plain vertices.
 * ============================================================================= */

#include "render3d/depth3d_model_internal.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render3d/skin3d_internal.h"

/* Weights a "matrix" of the rows: three rows of four. */
enum { WEIGHTS_A_MATRIX = 12 };
_Static_assert(sizeof(Skin3Matrix) == WEIGHTS_A_MATRIX * sizeof(float), "twelve weights travel as one matrix of the rows");
_Static_assert(DEPTH3_MODEL_MAX_TARGETS % 4 == 0, "whole rows of weights");

/* ---- Pure arithmetic --------------------------------------------------------- */

Depth3ModelVertex depth3_model_vertex_morphed(const Depth3ModelVertex *v, const Depth3ModelMorph *mo, Uint32 index,
                                              const float *weights)
{
    Depth3ModelVertex out = *v;
    if (mo == NULL || weights == NULL || mo->deltas == NULL || index >= mo->vertex_count) return out;
    Vec3 p = vec3(v->x, v->y, v->z), n = vec3(v->nx, v->ny, v->nz);
    const Vec3 n0 = n;
    for (int t = 0; t < mo->targets; t++) {
        const float w = weights[t];
        if (w == 0.0f) continue;   /* (as the shader: a target at 0 is not read) */
        const float *d = &mo->deltas[((size_t)t * mo->vertex_count + index) * DEPTH3_MODEL_TARGET_FLOATS];
        p = vec3_add(p, vec3_scale(vec3(d[0], d[1], d[2]), w));
        n = vec3_add(n, vec3_scale(vec3(d[3], d[4], d[5]), w));
    }
    n = vec3_normalise(n, n0);   /* (as the shader: the normal as made when the deltas cancel it out) */
    out.x = p.x; out.y = p.y; out.z = p.z;
    out.nx = n.x; out.ny = n.y; out.nz = n.z;
    return out;
}

float depth3_model_morph_reach(const Depth3ModelMorph *mo, const float *weights)
{
    float reach = 0.0f;
    for (int t = 0; mo != NULL && weights != NULL && mo->reach != NULL && t < mo->targets; t++) {
        reach += SDL_fabsf(weights[t]) * mo->reach[t];
    }
    return reach;
}

/* ---- Set-up ------------------------------------------------------------------ */

/* Each target's reach (its longest point delta); false when a delta is not a finite number. */
static bool measure(Depth3ModelMorph *mo)
{
    const size_t n = (size_t)mo->targets * mo->vertex_count * DEPTH3_MODEL_TARGET_FLOATS;
    for (size_t i = 0; i < n; i++) {
        if (SDL_isinff(mo->deltas[i]) || SDL_isnanf(mo->deltas[i])) return false;
    }
    for (int t = 0; t < mo->targets; t++) {
        float most = 0.0f;
        for (Uint32 v = 0; v < mo->vertex_count; v++) {
            const float *d = &mo->deltas[((size_t)t * mo->vertex_count + v) * DEPTH3_MODEL_TARGET_FLOATS];
            most = SDL_max(most, vec3_length(vec3(d[0], d[1], d[2])));
        }
        mo->reach[t] = most;
    }
    return true;
}

bool depth3_model_morph_init(Depth3ModelMorph *mo, Depth3 *d, const Depth3Model *m, const float *deltas, int targets)
{
    SDL_memset(mo, 0, sizeof *mo);
    if (d == NULL || m == NULL || deltas == NULL || m->vertex_count == 0 || targets < 1 || targets > DEPTH3_MODEL_MAX_TARGETS) {
        SDL_Log("depth3: a model's morph needs a pass, a made model and its deltas, 1 to %d targets", DEPTH3_MODEL_MAX_TARGETS);
        return false;
    }
    const Uint64 bytes = (Uint64)targets * m->vertex_count * DEPTH3_MODEL_TARGET_FLOATS * sizeof(float);
    if (bytes > 0x7FFFFFFFu) {   /* (262144 vertices x 64 targets is 403 MB: under it) */
        SDL_Log("depth3: a model's morph of %llu bytes is too large", (unsigned long long)bytes);
        return false;
    }
    mo->deltas = SDL_malloc((size_t)bytes);
    mo->reach = SDL_malloc((size_t)targets * sizeof *mo->reach);
    mo->vertex_count = m->vertex_count;
    mo->targets = targets;
    if (mo->deltas == NULL || mo->reach == NULL) {
        depth3_model_morph_release(mo);
        return false;
    }
    SDL_memcpy(mo->deltas, deltas, (size_t)bytes);
    if (!measure(mo)) {
        SDL_Log("depth3: a model's morph has a delta that is not a finite number");
        depth3_model_morph_release(mo);
        return false;
    }
    if (d->collecting || d->gpu == NULL) return true;   /* headless: the CPU copy is the morph */
    if (!depth3_model_enable(d)) {
        depth3_model_morph_release(mo);
        return false;
    }
    depth3_model_morph_enable(d);
    const SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = (Uint32)bytes };
    mo->gpu = d->gpu;
    mo->buffer = gpu_create_buffer(d->gpu, &info, "model_morph.deltas");
    if (mo->buffer == NULL || !depth3_upload_buffer(d, mo->buffer, 0, deltas, (Uint32)bytes, false)) {
        SDL_Log("depth3: a model's morph of %d targets could not go to the GPU: %s", targets, SDL_GetError());
        depth3_model_morph_release(mo);
        return false;
    }
    return true;
}

void depth3_model_morph_release(Depth3ModelMorph *mo)
{
    if (mo->gpu != NULL && mo->buffer != NULL) gpu_release_buffer(mo->gpu, mo->buffer);   /* freed when the GPU is done with it */
    SDL_free(mo->deltas);
    SDL_free(mo->reach);
    SDL_memset(mo, 0, sizeof *mo);
}

/* ---- Each frame ---------------------------------------------------------------- */

Uint32 depth3_model_morph_put(Depth3 *d, const float *weights, int count)
{
    if (weights == NULL || count < 1 || count > DEPTH3_MODEL_MAX_TARGETS) {
        if (d->skin != NULL) d->skin->dropped++;
        return 0;
    }
    Skin3Matrix packed[DEPTH3_MODEL_MAX_TARGETS / WEIGHTS_A_MATRIX + 1];   /* 6 x 48 bytes, on the stack */
    const int matrices = (count + WEIGHTS_A_MATRIX - 1) / WEIGHTS_A_MATRIX;
    SDL_memset(packed, 0, sizeof packed);
    SDL_memcpy(packed, weights, (size_t)count * sizeof *weights);   /* the rest zeros: no target past 'count' moves */
    return skin3_put_pose(d, packed, matrices);
}

const float *depth3_model_morph_weights(const Depth3 *d, Uint32 weights, int *count)
{
    int matrices = 0;
    const Skin3Matrix *rows = skin3_pass_pose(d, weights, &matrices);
    *count = rows != NULL ? matrices * WEIGHTS_A_MATRIX : 0;
    return rows != NULL ? rows[0].m : NULL;
}

/* The copy's triangles into a collecting pass's array, morphed, bent and placed: all or none. */
static void collect_morphed(Depth3 *d, const Depth3Model *m, const Depth3ModelMorph *mo, const float *weights,
                            const Depth3ModelSkin *s, const Skin3Matrix *matrices, const Depth3Instance *in)
{
    if (d->vertices == NULL || d->count + m->index_count > d->capacity) {
        d->dropped += m->index_count;
        return;
    }
    for (Uint32 i = 0; i < m->index_count; i++) {
        const Uint32 k = m->indices[i];
        Depth3ModelVertex v = depth3_model_vertex_morphed(&m->vertices[k], mo, k, weights);
        if (s != NULL) v = depth3_model_vertex_skinned(&v, &s->vertices[k], matrices);
        v = depth3_model_vertex_placed(in, &v);
        Depth3Vertex out;
        SDL_memset(&out, 0, sizeof out);   /* no glow, the plain pattern, solid */
        out.x = v.x; out.y = v.y; out.z = v.z;
        out.nx = v.nx; out.ny = v.ny; out.nz = v.nz;
        out.r = in->tint.r; out.g = in->tint.g; out.b = in->tint.b;
        d->vertices[d->count++] = out;
    }
}

/* The sphere round the copy: the model's (or the bent copy's), wider by
 * the farthest the weights move a point, stretched as the joints and the
 * copy stretch it. */
static float morphed_bounds(const Depth3Model *m, const Depth3ModelMorph *mo, const float *weights, const Depth3ModelSkin *s,
                            const Skin3Matrix *matrices, int count, const Depth3Instance *in, Vec3 *centre)
{
    const float reach = depth3_model_morph_reach(mo, weights);
    if (s == NULL) return depth3_sphere_placed(m->centre, m->radius + reach, in->pos, in->x, in->y, in->z, centre);
    const float radius = depth3_model_skin_bounds(m, s, matrices, count, in, centre);
    Vec3 unused;
    const float stretched = reach * depth3_model_skin_stretch(matrices, count);
    return radius + depth3_sphere_placed(vec3(0.0f, 0.0f, 0.0f), stretched, in->pos, in->x, in->y, in->z, &unused);
}

void depth3_model_draw_morphed(Depth3 *d, const Depth3Model *m, const Depth3ModelMorph *mo, Uint32 weights,
                               const Depth3ModelSkin *s, Uint32 pose, const Depth3Material *mat, const Depth3Instance *in)
{
    int held = 0, bones = 0;
    const float *w = d->in_frame ? depth3_model_morph_weights(d, weights, &held) : NULL;
    const bool bent = s != NULL && pose != 0;
    const Skin3Matrix *matrices = bent ? skin3_pass_pose(d, pose, &bones) : NULL;
    if (w == NULL || m == NULL || mo == NULL || mat == NULL || m->index_count == 0 || mat->size == 0 ||
        mo->vertex_count != m->vertex_count || held < mo->targets ||
        (bent && (matrices == NULL || s->vertex_count != m->vertex_count || bones < s->joints))) {
        d->instances_dropped++;
        return;
    }
    if (d->collecting) {
        collect_morphed(d, m, mo, w, bent ? s : NULL, matrices, in);
        return;
    }
    if (m->buffer == NULL || mo->buffer == NULL || (bent && s->buffer == NULL) || mat->colour == NULL || d->model == NULL ||
        d->model->lit[DEPTH3_MODEL_MORPHED][0] == NULL) {
        d->instances_dropped++;
        return;
    }
    Vec3 centre;
    const float radius = morphed_bounds(m, mo, w, bent ? s : NULL, matrices, bones, in, &centre);
    const float sphere[4] = { centre.x, centre.y, centre.z, radius };
    /* The handles are each one's first row plus one. */
    const Depth3ModelShape shape = { bent ? s : NULL, bent ? (float)(pose - 1u) : -1.0f, mo, (float)(weights - 1u) };
    (void)depth3_model_list_add(d, m, mat, &shape, in, sphere);
}
