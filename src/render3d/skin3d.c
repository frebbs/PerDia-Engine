/* =============================================================================
 * render3d/skin3d.c: skeletons, poses and skinned meshes (see skin3d.h)
 *
 * The pure part of skinning: turns kept as quaternions, a skeleton's
 * skinning matrices from a pose, a vertex skinned on the CPU exactly as the
 * shader does it, and the meshes (their CPU copies here, their GPU buffers
 * through skin3d_gpu.c). Also the frame's side a game calls: putting poses
 * and palettes into the frame's rows and adding copies to its list, or, on
 * a collecting pass, writing the skinned triangles at once.
 * ============================================================================= */
#include "render3d/skin3d.h"
#include "render/gpu_ledger.h"   /* gpu_create_buffer / gpu_release_buffer: every GPU object counted */
#include "render3d/depth3d_mesh.h"   /* depth3_instance_vertex: the copy's place, as retained meshes have it */
#include "render3d/skin3d_internal.h"

/* ---- Turns -------------------------------------------------------------------- */

Skin3Quat skin3_quat_identity(void)
{
    return (Skin3Quat){ 0.0f, 0.0f, 0.0f, 1.0f };
}

Skin3Quat skin3_quat_axis(Vec3 axis, float angle)
{
    const Vec3 a = vec3_normalise(axis, vec3(0.0f, 0.0f, 0.0f));
    if (vec3_length(a) < 0.5f) return skin3_quat_identity();   /* no axis: no turn */
    const float s = SDL_sinf(0.5f * angle);
    return (Skin3Quat){ a.x * s, a.y * s, a.z * s, SDL_cosf(0.5f * angle) };
}

Skin3Quat skin3_quat_mul(Skin3Quat a, Skin3Quat b)
{
    return (Skin3Quat){
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

Vec3 skin3_quat_rotate(Skin3Quat q, Vec3 v)
{
    /* v + 2 u x (u x v + w v), with u the quaternion's (x, y, z): the turn
     * without building a matrix. */
    const Vec3 u = vec3(q.x, q.y, q.z);
    const Vec3 t = vec3_add(vec3_cross(u, v), vec3_scale(v, q.w));
    return vec3_add(v, vec3_scale(vec3_cross(u, t), 2.0f));
}

static Skin3Quat quat_unit(Skin3Quat q)
{
    const float len = SDL_sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(len > 1e-12f)) return skin3_quat_identity();   /* also a NaN */
    const float k = 1.0f / len;
    return (Skin3Quat){ q.x * k, q.y * k, q.z * k, q.w * k };
}

Skin3Quat skin3_quat_blend(Skin3Quat a, Skin3Quat b, float t)
{
    /* q and -q are the same turn: take the b nearer a, or the blend goes the long way round. */
    const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    const float s = dot < 0.0f ? -1.0f : 1.0f;
    const float u = 1.0f - t, v = t * s;
    return quat_unit((Skin3Quat){ a.x * u + b.x * v, a.y * u + b.y * v, a.z * u + b.z * v, a.w * u + b.w * v });
}

/* ---- Skeletons and poses ---------------------------------------------------------- */

void skin3_skeleton_clear(Skin3Skeleton *skel)
{
    SDL_memset(skel, 0, sizeof *skel);
}

int skin3_skeleton_add(Skin3Skeleton *skel, int parent, Vec3 joint)
{
    if (skel->count >= SKIN3_MAX_BONES || parent < -1 || parent >= skel->count) return -1;
    if (parent < 0 && skel->count > 0) return -1;   /* one root, the first bone */
    const int i = skel->count++;
    skel->bones[i] = (Skin3Bone){ parent, joint };
    return i;
}

bool skin3_skeleton_valid(const Skin3Skeleton *skel)
{
    if (skel->count < 1 || skel->count > SKIN3_MAX_BONES) return false;
    if (skel->bones[0].parent != -1) return false;
    for (int i = 1; i < skel->count; i++) {
        if (skel->bones[i].parent < 0 || skel->bones[i].parent >= i) return false;
    }
    return true;
}

void skin3_pose_bind(Skin3Pose *out, const Skin3Skeleton *skel)
{
    SDL_memset(out, 0, sizeof *out);
    out->count = SDL_clamp(skel->count, 0, SKIN3_MAX_BONES);
    for (int i = 0; i < SKIN3_MAX_BONES; i++) out->turn[i] = skin3_quat_identity();
}

void skin3_pose_blend(const Skin3Pose *a, const Skin3Pose *b, float t, Skin3Pose *out)
{
    const int n = SDL_min(a->count, b->count);
    const Vec3 shift = vec3_lerp(a->shift, b->shift, t);   /* read before 'out' (which may be 'a' or 'b') is written */
    for (int i = 0; i < n; i++) out->turn[i] = skin3_quat_blend(a->turn[i], b->turn[i], t);
    out->shift = shift;
    out->count = n;
}

/* The matrix of a turn 'q' and a move 't': rows of [R | t]. */
static Skin3Matrix matrix_of(Skin3Quat q, Vec3 t)
{
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    Skin3Matrix m = { {
        1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - z * w), 2.0f * (x * z + y * w), t.x,
        2.0f * (x * y + z * w), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z - x * w), t.y,
        2.0f * (x * z - y * w), 2.0f * (y * z + x * w), 1.0f - 2.0f * (x * x + y * y), t.z,
    } };
    return m;
}

/* Each bone's whole turn and where its joint has gone, for 'pose' ('turn'
 * and 'at' hold at least skel->count entries; the skeleton is valid). */
static void place_bones(const Skin3Skeleton *skel, const Skin3Pose *pose, Skin3Quat *turn, Vec3 *at)
{
    for (int i = 0; i < skel->count; i++) {
        const Skin3Bone *b = &skel->bones[i];
        const Skin3Quat own = i < pose->count ? pose->turn[i] : skin3_quat_identity();
        if (b->parent < 0) {
            turn[i] = quat_unit(own);
            at[i] = vec3_add(b->joint, pose->shift);
            continue;
        }
        const int p = b->parent;
        turn[i] = quat_unit(skin3_quat_mul(turn[p], own));
        at[i] = vec3_add(at[p], skin3_quat_rotate(turn[p], vec3_sub(b->joint, skel->bones[p].joint)));
    }
}

int skin3_pose_matrices(const Skin3Skeleton *skel, const Skin3Pose *pose, Skin3Matrix *out, int room)
{
    if (!skin3_skeleton_valid(skel) || room < skel->count) return 0;
    Skin3Quat turn[SKIN3_MAX_BONES];
    Vec3 at[SKIN3_MAX_BONES];
    place_bones(skel, pose, turn, at);
    for (int i = 0; i < skel->count; i++) {
        /* p -> R (p - joint) + at = R p + (at - R joint) */
        const Vec3 move = vec3_sub(at[i], skin3_quat_rotate(turn[i], skel->bones[i].joint));
        out[i] = matrix_of(turn[i], move);
    }
    return skel->count;
}

Vec3 skin3_pose_point(const Skin3Skeleton *skel, const Skin3Pose *pose, int bone, Vec3 p)
{
    if (!skin3_skeleton_valid(skel) || bone < 0 || bone >= skel->count) return p;
    Skin3Quat turn[SKIN3_MAX_BONES];
    Vec3 at[SKIN3_MAX_BONES];
    place_bones(skel, pose, turn, at);
    return vec3_add(at[bone], skin3_quat_rotate(turn[bone], vec3_sub(p, skel->bones[bone].joint)));
}

Vec3 skin3_matrix_point(const Skin3Matrix *m, Vec3 p)
{
    const float *r = m->m;
    return vec3(r[0] * p.x + r[1] * p.y + r[2] * p.z + r[3], r[4] * p.x + r[5] * p.y + r[6] * p.z + r[7],
                r[8] * p.x + r[9] * p.y + r[10] * p.z + r[11]);
}

Vec3 skin3_matrix_dir(const Skin3Matrix *m, Vec3 v)
{
    const float *r = m->m;
    return vec3(r[0] * v.x + r[1] * v.y + r[2] * v.z, r[4] * v.x + r[5] * v.y + r[6] * v.z, r[8] * v.x + r[9] * v.y + r[10] * v.z);
}

/* ---- Vertices -------------------------------------------------------------------- */

void skin3_vertex_weights(Skin3Vertex *v, const int *bones, const float *shares, int count)
{
    count = SDL_clamp(count, 1, SKIN3_WEIGHTS);
    float total = 0.0f;
    for (int i = 0; i < count; i++) total += SDL_max(shares[i], 0.0f);
    int sum = 0, largest = 0;
    for (int i = 0; i < SKIN3_WEIGHTS; i++) {
        const bool used = i < count;
        v->bone[i] = used ? (Uint8)SDL_clamp(bones[i], 0, SKIN3_MAX_BONES - 1) : 0;
        const float share = !used ? 0.0f : total > 0.0f ? SDL_max(shares[i], 0.0f) / total : (i == 0 ? 1.0f : 0.0f);
        v->weight[i] = (Uint8)(share * 255.0f + 0.5f);
        sum += v->weight[i];
        if (v->weight[i] > v->weight[largest]) largest = i;
    }
    /* What rounding left over (or took too much) goes to the largest share, so they add to exactly 255. */
    v->weight[largest] = (Uint8)(v->weight[largest] + (255 - sum));
}

Depth3Vertex skin3_vertex_posed(const Skin3Vertex *v, const Skin3Matrix *matrices, const Skin3Palette *palette,
                                const Depth3Instance *in)
{
    Vec3 p = vec3(v->x, v->y, v->z), n = vec3(v->nx, v->ny, v->nz);
    if (matrices != NULL) {
        Vec3 sp = vec3(0.0f, 0.0f, 0.0f), sn = vec3(0.0f, 0.0f, 0.0f);
        for (int i = 0; i < SKIN3_WEIGHTS; i++) {
            if (v->weight[i] == 0) continue;
            const float w = (float)v->weight[i] / 255.0f;
            const Skin3Matrix *m = &matrices[v->bone[i]];
            sp = vec3_add(sp, vec3_scale(skin3_matrix_point(m, p), w));
            sn = vec3_add(sn, vec3_scale(skin3_matrix_dir(m, n), w));
        }
        p = sp;
        n = vec3_normalise(sn, n);
    }
    Depth3Vertex out;
    SDL_memset(&out, 0, sizeof out);
    out.x = p.x; out.y = p.y; out.z = p.z;
    out.nx = n.x; out.ny = n.y; out.nz = n.z;
    Color c = { v->r, v->g, v->b, 1.0f };
    if (palette != NULL && v->paint > 0 && v->paint < SKIN3_PAINTS) {
        const Color k = palette->paint[v->paint];
        c = (Color){ c.r * k.r, c.g * k.g, c.b * k.b, 1.0f };
    }
    out.r = c.r; out.g = c.g; out.b = c.b;
    out.pattern = (float)v->pattern;
    return in != NULL ? depth3_instance_vertex(in, &out) : out;
}

/* ---- Meshes ---------------------------------------------------------------------- */

static bool mesh_arguments_ok(const Skin3Vertex *vertices, Uint32 vertex_count, const Uint16 *indices, Uint32 index_count)
{
    if (vertices == NULL || indices == NULL) return false;
    if (vertex_count < 3 || vertex_count > SKIN3_MAX_VERTICES) return false;
    if (index_count < 3 || index_count % 3 != 0 || index_count > SKIN3_MAX_INDICES) return false;
    for (Uint32 i = 0; i < index_count; i++) {
        if (indices[i] >= vertex_count) return false;
    }
    return true;
}

/* The sphere round the mesh: centred in its box, as wide as the farthest
 * vertex, then a quarter wider (and 0.2 m more), so a limb swung out by a
 * pose stays inside it. */
static void mesh_sphere(Skin3Mesh *m)
{
    Vec3 lo = vec3(m->vertices[0].x, m->vertices[0].y, m->vertices[0].z), hi = lo;
    int highest = 0;
    for (Uint32 i = 0; i < m->vertex_count; i++) {
        const Skin3Vertex *v = &m->vertices[i];
        lo = vec3(SDL_min(lo.x, v->x), SDL_min(lo.y, v->y), SDL_min(lo.z, v->z));
        hi = vec3(SDL_max(hi.x, v->x), SDL_max(hi.y, v->y), SDL_max(hi.z, v->z));
        for (int k = 0; k < SKIN3_WEIGHTS; k++) {
            if (v->weight[k] > 0) highest = SDL_max(highest, (int)v->bone[k]);
        }
    }
    m->centre = vec3_scale(vec3_add(lo, hi), 0.5f);
    float far2 = 0.0f;
    for (Uint32 i = 0; i < m->vertex_count; i++) {
        const Vec3 to = vec3_sub(vec3(m->vertices[i].x, m->vertices[i].y, m->vertices[i].z), m->centre);
        far2 = SDL_max(far2, vec3_dot(to, to));
    }
    m->radius = SDL_sqrtf(far2) * 1.25f + 0.2f;
    m->bones = highest + 1;
}

void skin3_mesh_release(Skin3Mesh *m)
{
    if (m->gpu != NULL) {
        if (m->buffer != NULL) gpu_release_buffer(m->gpu, m->buffer);
        if (m->index_buffer != NULL) gpu_release_buffer(m->gpu, m->index_buffer);
    }
    SDL_free(m->vertices);   /* SDL_free(NULL) is safe */
    SDL_free(m->indices);
    SDL_memset(m, 0, sizeof *m);
}

/* The mesh's two GPU buffers, filled. False (logged) if the GPU refused. */
static bool mesh_upload(Skin3Mesh *m, Depth3 *d)
{
    const Uint32 vertex_bytes = m->vertex_count * (Uint32)sizeof *m->vertices;
    /* Index buffers are copied in whole 4-byte words: an odd count of 16-bit numbers is padded by one. */
    const Uint32 index_bytes = ((m->index_count * (Uint32)sizeof *m->indices) + 3u) & ~3u;
    const SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = vertex_bytes };
    const SDL_GPUBufferCreateInfo ib = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = index_bytes };
    m->gpu = d->gpu;
    m->buffer = gpu_create_buffer(d->gpu, &vb, "skin3.vertices");
    m->index_buffer = gpu_create_buffer(d->gpu, &ib, "skin3.indices");
    if (m->buffer == NULL || m->index_buffer == NULL) return false;
    if (!depth3_upload_buffer(d, m->buffer, 0, m->vertices, vertex_bytes, false)) return false;
    /* The CPU copy is allocated with the padding (skin3_mesh_init), so reading index_bytes from it is safe. */
    return depth3_upload_buffer(d, m->index_buffer, 0, m->indices, index_bytes, false);
}

bool skin3_mesh_init(Skin3Mesh *m, Depth3 *d, const Skin3Vertex *vertices, Uint32 vertex_count, const Uint16 *indices,
                     Uint32 index_count)
{
    SDL_memset(m, 0, sizeof *m);
    if (d == NULL || !mesh_arguments_ok(vertices, vertex_count, indices, index_count)) {
        SDL_Log("skin3: a mesh needs 3 to %d vertices and whole triangles of numbers below their count", SKIN3_MAX_VERTICES);
        return false;
    }
    struct Skin3Pass *p = skin3_pass_get(d);
    m->vertices = SDL_malloc(vertex_count * sizeof *m->vertices);
    m->indices = SDL_calloc(index_count + 1u, sizeof *m->indices);   /* one more: room for the GPU copy's padding */
    if (p == NULL || m->vertices == NULL || m->indices == NULL) {
        skin3_mesh_release(m);
        return false;
    }
    SDL_memcpy(m->vertices, vertices, vertex_count * sizeof *vertices);
    SDL_memcpy(m->indices, indices, index_count * sizeof *indices);
    m->vertex_count = vertex_count;
    m->index_count = index_count;
    mesh_sphere(m);
    m->id = ++p->mesh_ids;   /* the same order every run: the draws' order */
    if (d->collecting || d->gpu == NULL) return true;   /* headless: the CPU copies are the mesh */
    if (!skin3_pass_enable_gpu(d) || !mesh_upload(m, d)) {
        SDL_Log("skin3: a skinned mesh could not go to the GPU: %s", SDL_GetError());
        skin3_mesh_release(m);
        return false;
    }
    return true;
}

Uint32 skin3_mesh_bake(const Skin3Mesh *m, const Skin3Matrix *matrices, const Skin3Palette *palette, Depth3Vertex *out,
                       Uint32 room)
{
    if (m->vertices == NULL || m->indices == NULL || room < m->index_count) return 0;
    for (Uint32 i = 0; i < m->index_count; i++) out[i] = skin3_vertex_posed(&m->vertices[m->indices[i]], matrices, palette, NULL);
    return m->index_count;
}

/* ---- A frame ---------------------------------------------------------------------- */

/* Room for 'rows' more rows this frame: the first one's number, or -1 (counted). */
static int take_rows(Depth3 *d, Uint32 rows)
{
    struct Skin3Pass *p = d->in_frame ? skin3_pass_get(d) : NULL;
    if (p == NULL) return -1;
    if (rows == 0 || p->row_count + rows > SKIN3_MAX_ROWS) {
        p->dropped++;
        return -1;
    }
    const int first = (int)p->row_count;
    p->row_count += rows;
    return first;
}

Uint32 skin3_put_pose(Depth3 *d, const Skin3Matrix *matrices, int count)
{
    if (matrices == NULL || count < 1 || count > SKIN3_MAX_POSE_BONES) {
        if (d->skin != NULL) d->skin->dropped++;
        return 0;
    }
    const int first = take_rows(d, (Uint32)count * SKIN3_ROWS_BONE);
    if (first < 0) return 0;
    /* A Skin3Matrix is exactly three rows of four floats, as the rows are kept. */
    SDL_memcpy(d->skin->rows[first], matrices, (size_t)count * sizeof *matrices);
    d->skin->pose_bones[first] = (Uint8)count;
    return (Uint32)first + 1u;   /* 0 means none: the handle is the first row plus one */
}

const Skin3Matrix *skin3_pass_pose(const Depth3 *d, Uint32 handle, int *bones)
{
    const struct Skin3Pass *p = d->skin;
    *bones = 0;
    if (p == NULL || handle == 0 || handle > p->row_count || p->pose_bones[handle - 1] == 0) return NULL;
    *bones = p->pose_bones[handle - 1];
    /* Three rows of four floats a bone: a Skin3Matrix each, as skin3_put_pose copied them. */
    return (const Skin3Matrix *)(const void *)p->rows[handle - 1];
}

Uint32 skin3_put_palette(Depth3 *d, const Skin3Palette *palette)
{
    if (palette == NULL) {
        if (d->skin != NULL) d->skin->dropped++;
        return 0;
    }
    const int first = take_rows(d, SKIN3_PAINTS);
    if (first < 0) return 0;
    d->skin->pose_bones[first] = 0;   /* a palette, never a pose */
    for (int k = 0; k < SKIN3_PAINTS; k++) {
        const Color c = palette->paint[k];
        float *row = d->skin->rows[first + k];
        row[0] = c.r; row[1] = c.g; row[2] = c.b; row[3] = 1.0f;
    }
    return (Uint32)first + 1u;
}

/* The pose matrices and palette a handle names, read back from the rows (a collecting pass). */
static void collect_copy(Depth3 *d, const Skin3Mesh *m, const Depth3Instance *in, Uint32 pose, Uint32 palette)
{
    const struct Skin3Pass *p = d->skin;
    const Skin3Matrix *matrices = NULL;
    Skin3Matrix bones[SKIN3_MAX_BONES];
    if (pose > 0) {
        /* Every bone the mesh names (skin3_draw checked the pose has them); the rest as made (the identity). */
        for (int b = 0; b < SKIN3_MAX_BONES; b++) {
            const Uint32 row = pose - 1u + (Uint32)b * SKIN3_ROWS_BONE;
            if (b < m->bones) SDL_memcpy(&bones[b], p->rows[row], sizeof bones[b]);
            else bones[b] = matrix_of(skin3_quat_identity(), vec3(0.0f, 0.0f, 0.0f));
        }
        matrices = bones;
    }
    Skin3Palette colours;
    const Skin3Palette *pal = NULL;
    if (palette > 0) {
        for (int k = 0; k < SKIN3_PAINTS; k++) {
            const float *row = p->rows[palette - 1u + (Uint32)k];
            colours.paint[k] = (Color){ row[0], row[1], row[2], 1.0f };
        }
        pal = &colours;
    }
    if (d->vertices == NULL || d->count + m->index_count > d->capacity) {
        d->dropped += m->index_count;   /* all or none, as a mesh copy */
        return;
    }
    for (Uint32 i = 0; i < m->index_count; i++) {
        d->vertices[d->count++] = skin3_vertex_posed(&m->vertices[m->indices[i]], matrices, pal, in);
    }
}

static void set4(float *out, Vec3 v, float w)
{
    out[0] = v.x; out[1] = v.y; out[2] = v.z; out[3] = w;
}

void skin3_draw(Depth3 *d, const Skin3Mesh *m, const Depth3Instance *in, Uint32 pose, Uint32 palette)
{
    struct Skin3Pass *p = d->skin;
    /* A pose handle must be a pose of this frame with every bone the mesh names; a palette handle eight rows of it. */
    const bool pose_ok = p != NULL && m != NULL && (pose == 0 || (pose <= p->row_count && p->pose_bones[pose - 1u] >= m->bones));
    const bool palette_ok = p != NULL && (palette == 0 || palette + SKIN3_PAINTS - 1u <= p->row_count);
    if (!d->in_frame || m == NULL || m->index_count == 0 || p == NULL || !pose_ok || !palette_ok) {
        if (p != NULL) p->dropped++;
        return;
    }
    if (d->collecting) {
        collect_copy(d, m, in, pose, palette);
        d->skin_count++;
        return;
    }
    if (m->buffer == NULL || p->pipeline == NULL || d->skin_count >= SKIN3_MAX_DRAWS) {
        p->dropped++;
        return;
    }
    Skin3Item *it = &p->items[d->skin_count++];
    it->mesh = m;
    it->casts = d->cast_end == UINT32_MAX ? 1u : 0u;   /* no depth3_end_casters yet: it casts */
    it->passes = 0u;
    it->seq = d->skin_count - 1u;
    Vec3 centre;
    it->sphere[3] = depth3_sphere_placed(m->centre, m->radius, in->pos, in->x, in->y, in->z, &centre);
    it->sphere[0] = centre.x; it->sphere[1] = centre.y; it->sphere[2] = centre.z;
    set4(it->gpu.pos, in->pos, in->glow);
    set4(it->gpu.x, in->x, in->tint.r);
    set4(it->gpu.y, in->y, in->tint.g);
    set4(it->gpu.z, in->z, in->tint.b);
    it->gpu.ref[0] = pose > 0 ? (float)(pose - 1u) : -1.0f;
    it->gpu.ref[1] = palette > 0 ? (float)(palette - 1u) : -1.0f;
    it->gpu.ref[2] = 0.0f;
    it->gpu.ref[3] = 0.0f;
}

Skin3Stats skin3_stats(const Depth3 *d)
{
    Skin3Stats s = { 0 };
    if (d->skin == NULL) return s;
    s.draws = d->skin_count;
    s.rows = d->skin->row_count;
    s.dropped = d->skin->dropped;
    s.in_main = d->skin->in_main;
    return s;
}
