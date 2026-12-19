/* =============================================================================
 * render3d/depth3d_model_skin.c: textured models that bend (see depth3d_model_skin.h)
 *
 * A Depth3ModelSkin is a vertex buffer of joints and weights, bound in slot
 * 1 beside the model's own vertices; its copies go in the textured models'
 * list (render3d/depth3d_model.c) with their pose's first row in the block
 * 'Model', and that file draws them with their own pipelines
 * (render3d/depth3d_model_pipes.c: engine_depth3d_model_skin.vert with the
 * still models' fragment shaders; engine_shadow3d_model_skin.vert into the
 * shadow maps). The poses are the skinned figures' rows (render3d/skin3d.h):
 * skin3_put_pose fills them, and the figures' pass sends them to the GPU
 * each frame (skin3_pass_prepare), even in a frame with no figure.
 * ============================================================================= */

#include "render3d/depth3d_model_internal.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render3d/skin3d_internal.h"

/* ---- Pure arithmetic --------------------------------------------------------- */

Depth3ModelSkinVertex depth3_model_skin_weights(const int joints[4], const float shares[4])
{
    Depth3ModelSkinVertex v;
    float total = 0.0f;
    for (int i = 0; i < 4; i++) total += SDL_max(shares[i], 0.0f);
    int sum = 0, largest = 0;
    for (int i = 0; i < 4; i++) {
        const float share = total > 0.0f ? SDL_max(shares[i], 0.0f) / total : (i == 0 ? 1.0f : 0.0f);
        v.weight[i] = (Uint8)(share * 255.0f + 0.5f);
        sum += v.weight[i];
        if (v.weight[i] > v.weight[largest]) largest = i;
    }
    /* What rounding left over (or took too much) goes to the largest share: exactly 255 in all. */
    v.weight[largest] = (Uint8)(v.weight[largest] + (255 - sum));
    for (int i = 0; i < 4; i++) v.joint[i] = v.weight[i] > 0 ? (Uint8)SDL_clamp(joints[i], 0, 255) : 0;   /* unused: joint 0 */
    return v;
}

Depth3ModelVertex depth3_model_vertex_skinned(const Depth3ModelVertex *v, const Depth3ModelSkinVertex *w,
                                              const Skin3Matrix *matrices)
{
    Depth3ModelVertex out = *v;
    if (matrices == NULL) return out;
    const Vec3 p = vec3(v->x, v->y, v->z), n = vec3(v->nx, v->ny, v->nz), t = vec3(v->tx, v->ty, v->tz);
    Vec3 sp = vec3(0.0f, 0.0f, 0.0f), sn = sp, st = sp;
    for (int i = 0; i < 4; i++) {
        if (w->weight[i] == 0) continue;
        const float share = (float)w->weight[i] / 255.0f;
        const Skin3Matrix *m = &matrices[w->joint[i]];
        sp = vec3_add(sp, vec3_scale(skin3_matrix_point(m, p), share));
        sn = vec3_add(sn, vec3_scale(skin3_matrix_dir(m, n), share));
        st = vec3_add(st, vec3_scale(skin3_matrix_dir(m, t), share));
    }
    sn = vec3_normalise(sn, n);   /* (as the shader: the input itself when they cancel out) */
    st = vec3_normalise(st, t);
    out.x = sp.x; out.y = sp.y; out.z = sp.z;
    out.nx = sn.x; out.ny = sn.y; out.nz = sn.z;
    out.tx = st.x; out.ty = st.y; out.tz = st.z;
    return out;
}

/* The longest of a matrix's three axes: how much it can stretch a sphere. */
static float matrix_stretch(const Skin3Matrix *m)
{
    float most = 0.0f;
    for (int c = 0; c < 3; c++) {
        const Vec3 axis = vec3(m->m[c], m->m[4 + c], m->m[8 + c]);
        most = SDL_max(most, vec3_length(axis));
    }
    return most;
}

float depth3_model_skin_stretch(const Skin3Matrix *matrices, int count)
{
    float most = 0.0f;
    for (int j = 0; matrices != NULL && j < count; j++) most = SDL_max(most, matrix_stretch(&matrices[j]));
    return matrices != NULL ? most : 1.0f;   /* no pose: as made */
}

float depth3_model_skin_bounds(const Depth3Model *m, const Depth3ModelSkin *s, const Skin3Matrix *matrices, int count,
                               const Depth3Instance *in, Vec3 *centre)
{
    if (matrices == NULL || s->spheres == NULL || count < s->joints) return depth3_model_bounds(m, in, centre);
    /* The box round every joint's sphere where its joint carries it, then the sphere round the box. */
    Vec3 lo = vec3(0.0f, 0.0f, 0.0f), hi = lo;
    bool any = false;
    for (int j = 0; j < s->joints; j++) {
        const float *sp = &s->spheres[j * 4];
        if (sp[3] < 0.0f) continue;   /* no vertex follows it */
        const Vec3 c = skin3_matrix_point(&matrices[j], vec3(sp[0], sp[1], sp[2]));
        const float r = sp[3] * matrix_stretch(&matrices[j]);
        const Vec3 a = vec3_sub(c, vec3(r, r, r)), b = vec3_add(c, vec3(r, r, r));
        lo = any ? vec3(SDL_min(lo.x, a.x), SDL_min(lo.y, a.y), SDL_min(lo.z, a.z)) : a;
        hi = any ? vec3(SDL_max(hi.x, b.x), SDL_max(hi.y, b.y), SDL_max(hi.z, b.z)) : b;
        any = true;
    }
    if (!any) return depth3_model_bounds(m, in, centre);
    const Vec3 mid = vec3_scale(vec3_add(lo, hi), 0.5f);
    return depth3_sphere_placed(mid, vec3_length(vec3_sub(hi, mid)) * 1.0001f + 1e-6f, in->pos, in->x, in->y, in->z, centre);
}

/* ---- The frame's rows ---------------------------------------------------------- */

SDL_GPUBuffer *depth3_model_skin_rows(const Depth3 *d)
{
    return skin3_pass_rows(d);
}

/* ---- Skins ---------------------------------------------------------------------- */

/* Each joint's sphere round the vertices it moves (as bound): centred in their box, as wide as the farthest. */
static void joint_spheres(Depth3ModelSkin *s, const Depth3Model *m)
{
    for (int j = 0; j < s->joints; j++) {
        Vec3 lo = vec3(0.0f, 0.0f, 0.0f), hi = lo;
        bool any = false;
        for (Uint32 i = 0; i < m->vertex_count; i++) {
            const Depth3ModelSkinVertex *w = &s->vertices[i];
            const bool moves = (w->joint[0] == j && w->weight[0] > 0) || (w->joint[1] == j && w->weight[1] > 0) ||
                               (w->joint[2] == j && w->weight[2] > 0) || (w->joint[3] == j && w->weight[3] > 0);
            if (!moves) continue;
            const Vec3 p = vec3(m->vertices[i].x, m->vertices[i].y, m->vertices[i].z);
            lo = any ? vec3(SDL_min(lo.x, p.x), SDL_min(lo.y, p.y), SDL_min(lo.z, p.z)) : p;
            hi = any ? vec3(SDL_max(hi.x, p.x), SDL_max(hi.y, p.y), SDL_max(hi.z, p.z)) : p;
            any = true;
        }
        float *sp = &s->spheres[j * 4];
        const Vec3 c = vec3_scale(vec3_add(lo, hi), 0.5f);
        sp[0] = c.x; sp[1] = c.y; sp[2] = c.z;
        sp[3] = any ? vec3_length(vec3_sub(hi, c)) : -1.0f;   /* -1: no vertex follows it */
    }
}

bool depth3_model_skin_init(Depth3ModelSkin *s, Depth3 *d, const Depth3Model *m, const Depth3ModelSkinVertex *v)
{
    SDL_memset(s, 0, sizeof *s);
    if (d == NULL || m == NULL || v == NULL || m->vertices == NULL || m->vertex_count == 0) {
        SDL_Log("depth3: a model's skin needs a pass, a made model and its weights");
        return false;
    }
    const Uint32 bytes = m->vertex_count * (Uint32)sizeof *v;
    for (Uint32 i = 0; i < m->vertex_count; i++) {
        for (int k = 0; k < 4; k++) s->joints = SDL_max(s->joints, v[i].joint[k] + 1);
    }
    s->vertices = SDL_malloc(bytes);
    s->spheres = SDL_malloc((size_t)s->joints * 4u * sizeof *s->spheres);
    if (s->vertices == NULL || s->spheres == NULL) {
        depth3_model_skin_release(s);
        return false;
    }
    SDL_memcpy(s->vertices, v, bytes);
    s->vertex_count = m->vertex_count;
    joint_spheres(s, m);
    if (d->collecting || d->gpu == NULL) return true;   /* headless: the CPU copy is the skin */
    if (!depth3_model_enable(d)) {
        depth3_model_skin_release(s);
        return false;
    }
    depth3_model_skin_enable(d);
    const SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
    s->gpu = d->gpu;
    s->buffer = gpu_create_buffer(d->gpu, &info, "model_skin.weights");
    if (s->buffer == NULL || !depth3_upload_buffer(d, s->buffer, 0, v, bytes, false)) {
        SDL_Log("depth3: a model's skin of %u vertices could not go to the GPU: %s", (unsigned)m->vertex_count, SDL_GetError());
        depth3_model_skin_release(s);
        return false;
    }
    return true;
}

void depth3_model_skin_release(Depth3ModelSkin *s)
{
    if (s->gpu != NULL && s->buffer != NULL) gpu_release_buffer(s->gpu, s->buffer);   /* freed when the GPU is done with it */
    SDL_free(s->vertices);
    SDL_free(s->spheres);
    SDL_memset(s, 0, sizeof *s);
}

/* ---- Each frame ----------------------------------------------------------------- */

/* The copy's triangles into a collecting pass's array, skinned and placed: all or none. */
static void collect_skinned(Depth3 *d, const Depth3Model *m, const Depth3ModelSkin *s, const Skin3Matrix *matrices,
                            const Depth3Instance *in)
{
    if (d->vertices == NULL || d->count + m->index_count > d->capacity) {
        d->dropped += m->index_count;
        return;
    }
    for (Uint32 i = 0; i < m->index_count; i++) {
        const Uint32 k = m->indices[i];
        const Depth3ModelVertex bent = depth3_model_vertex_skinned(&m->vertices[k], &s->vertices[k], matrices);
        const Depth3ModelVertex v = depth3_model_vertex_placed(in, &bent);
        Depth3Vertex out;
        SDL_memset(&out, 0, sizeof out);   /* no glow, the plain pattern, solid */
        out.x = v.x; out.y = v.y; out.z = v.z;
        out.nx = v.nx; out.ny = v.ny; out.nz = v.nz;
        out.r = in->tint.r; out.g = in->tint.g; out.b = in->tint.b;
        d->vertices[d->count++] = out;
    }
}

void depth3_model_draw_skinned(Depth3 *d, const Depth3Model *m, const Depth3ModelSkin *s, const Depth3Material *mat,
                               const Depth3Instance *in, Uint32 pose)
{
    int count = 0;
    const Skin3Matrix *matrices = d->in_frame ? skin3_pass_pose(d, pose, &count) : NULL;
    if (matrices == NULL || m == NULL || s == NULL || mat == NULL || m->index_count == 0 || mat->size == 0 ||
        s->vertex_count != m->vertex_count || count < s->joints) {
        d->instances_dropped++;
        return;
    }
    if (d->collecting) {
        collect_skinned(d, m, s, matrices, in);
        return;
    }
    if (m->buffer == NULL || s->buffer == NULL || mat->colour == NULL || d->model == NULL || d->model->lit[DEPTH3_MODEL_BENT][0] == NULL) {
        d->instances_dropped++;
        return;
    }
    Vec3 centre;
    const float radius = depth3_model_skin_bounds(m, s, matrices, count, in, &centre);
    const float sphere[4] = { centre.x, centre.y, centre.z, radius };
    const Depth3ModelShape bent = { s, (float)(pose - 1u), NULL, 0.0f };   /* the handle is the first row plus one */
    (void)depth3_model_list_add(d, m, mat, &bent, in, sphere);
}
