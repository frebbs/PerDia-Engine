/* =============================================================================
 * render3d/depth3d_mesh.c: retained meshes and their instances (see
 * depth3d_mesh.h)
 *
 * A mesh's vertices go to a GPU buffer once. Each frame depth3_mesh_draw
 * appends an entry to the pass's instance list (a fixed array: a pointer to
 * the mesh, the order it came in, whether it casts, and its 20 floats for
 * the GPU). depth3_end then sorts the list BY MESH (by the number each mesh
 * was given as it was made, so two runs of the program draw in the same
 * order wherever their memory lies), so every mesh's copies lie side by
 * side, copies the floats to the instance buffer, and draws
 * each run of one mesh in one instanced draw: the instance buffer is bound
 * at the run's first entry (its byte offset), and the GPU steps through it
 * once per instance (SDL_GPU_VERTEXINPUTRATE_INSTANCE) while it steps
 * through the mesh's vertices once per vertex.
 *
 * CULLING (render3d/depth3d_cull.h). Each entry keeps the sphere round its
 * copy (worked out as it is added). Once sorted, depth3_end asks for each
 * entry in which passes it may be drawn (the main pass, each shadow map),
 * and the instance buffer gets each pass's entries one after another: the
 * main pass's from 0, then the first shadow map's, then the second's
 * (d->cull.pass_first). A pass's draw walks the sorted list, counts its
 * own entries, and draws each mesh's run of them in one instanced draw.
 *
 * ANCHORED PATTERNS (depth3_mesh_set_anchored). Whether a mesh's patterns are
 * placed in its own space is one flag per MESH, and the lit pass draws one
 * mesh at a time, so the flag is a small uniform block (Depth3MeshUniforms)
 * pushed before each mesh's instanced draw: no instance grows (its five
 * rows are all in use), and a mesh with a thousand copies pushes it once.
 * ============================================================================= */
#include "render3d/depth3d_mesh.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_lamp_shadow_internal.h"   /* the lamps' tiles: their copies and signatures */
#include "core/sort.h"   /* sort_array: the instances sorted every frame without allocating */

#include <stddef.h>   /* offsetof */
#include <stdint.h>   /* uintptr_t: an address as a number (the last resort in depth3_mesh_order) */

/* The GPU's view of one instance: five vec4s (engine_depth3d_mesh.vert's inst_ inputs). */
enum { INSTANCE_FLOATS = 20, INSTANCE_ROWS = INSTANCE_FLOATS / 4 };
static const Uint32 INSTANCE_BYTES = INSTANCE_FLOATS * sizeof(float);
_Static_assert(sizeof(Depth3GpuInstance) == INSTANCE_FLOATS * sizeof(float), "a GPU-written instance is the pass's own");

/* The block 'Mesh' (set 1, binding 1) of engine_depth3d_mesh.vert, member for
 * member, pushed to vertex uniform slot 1 before each mesh's lit draw
 * (std140: one vec4, 16 bytes; render3d/depth3d_internal.h says why it is
 * checked when the code compiles). */
typedef struct Depth3MeshUniforms {
    float flags[4];   /* x: 1 if the mesh is anchored (its patterns in its own space), else 0; y, z, w: unused */
} Depth3MeshUniforms;
_Static_assert(sizeof(Depth3MeshUniforms) == 16, "engine_depth3d_mesh.vert, block Mesh: 16 bytes");
_Static_assert(offsetof(Depth3MeshUniforms, flags) == 0, "engine_depth3d_mesh.vert, block Mesh: mesh_flags");

/* One entry of the frame's list. Private: depth3d.h only names the struct. */
struct Depth3InstanceItem {
    const Depth3Mesh *mesh;       /* BORROWED until depth3_end */
    Uint32            order;      /* the order it was added: sorting keeps it, so frames are repeatable */
    Uint32            casts;      /* 1: added before depth3_end_casters */
    Uint32            passes;     /* the passes it is drawn in (bit 0 main, 1 + c shadow map c): set in depth3_mesh_upload */
    float             sphere[4];  /* x, y, z: the centre of the sphere round it, w: its radius (world) */
    Depth3Reach       reach;      /* how far it is drawn (zeros: no limit) */
    float             gpu[INSTANCE_FLOATS];
};
typedef struct Depth3InstanceItem Depth3InstanceItem;

/* ---- The transform (the shader's arithmetic, on the CPU) --------------------- */

Depth3Instance depth3_instance(Vec3 pos, float yaw, float scale)
{
    const float s = SDL_sinf(yaw), c = SDL_cosf(yaw);
    /* The same right and ahead as frame3_yaw and basis3_from_yaw_pitch_roll. */
    return (Depth3Instance){
        .pos = pos,
        .x = vec3(c * scale, 0.0f, -s * scale),
        .y = vec3(0.0f, scale, 0.0f),
        .z = vec3(s * scale, 0.0f, c * scale),
        .tint = { 1.0f, 1.0f, 1.0f, 1.0f },
        .glow = 1.0f,
    };
}

/* A face's own see-through joined with an instance's: what is left of each
 * is multiplied (two half see-through layers leave a quarter). A veil's
 * stays a veil (DEPTH3_VEIL + its value). None from the instance: as it was. */
static float joined_see_through(float own, float extra)
{
    extra = SDL_clamp(extra, 0.0f, 1.0f);
    if (extra <= 0.0f) return own;
    const bool veil = own >= DEPTH3_VEIL;
    const float base = veil ? own - DEPTH3_VEIL : own;
    const float joined = 1.0f - (1.0f - base) * (1.0f - extra);
    return veil ? DEPTH3_VEIL + joined : joined;
}

Depth3Vertex depth3_instance_vertex(const Depth3Instance *in, const Depth3Vertex *v)
{
    return depth3_instance_vertex_look(in, NULL, v);
}

Depth3Vertex depth3_instance_vertex_look(const Depth3Instance *in, const Depth3InstanceLook *look, const Depth3Vertex *v)
{
    Depth3Vertex out = *v;   /* pattern and see-through as they were */
    const Vec3 p = vec3_add(in->pos, vec3_add(vec3_add(vec3_scale(in->x, v->x), vec3_scale(in->y, v->y)),
                                              vec3_scale(in->z, v->z)));
    /* The inverse transpose of [x y z] is its cofactor matrix over its
     * determinant: columns y x z, z x x, x x y. Only the determinant's sign
     * is kept (the length goes when the normal is made length 1). */
    const Vec3 c0 = vec3_cross(in->y, in->z), c1 = vec3_cross(in->z, in->x), c2 = vec3_cross(in->x, in->y);
    const float sign = vec3_dot(in->x, c0) < 0.0f ? -1.0f : 1.0f;
    const Vec3 n = vec3_scale(vec3_add(vec3_add(vec3_scale(c0, v->nx), vec3_scale(c1, v->ny)), vec3_scale(c2, v->nz)), sign);
    const Vec3 unit = vec3_normalise(n, vec3(v->nx, v->ny, v->nz));
    out.x = p.x; out.y = p.y; out.z = p.z;
    out.nx = unit.x; out.ny = unit.y; out.nz = unit.z;
    out.r = v->r * in->tint.r;
    out.g = v->g * in->tint.g;
    out.b = v->b * in->tint.b;
    out.emissive = v->emissive * in->glow;
    if (look != NULL) out.see_through = joined_see_through(v->see_through, look->see_through);
    return out;
}

/* ---- Set-up --------------------------------------------------------------------- */

/* The vertex inputs both mesh pipelines read: slot 0 the mesh, slot 1 the
 * instances. 'full': all four of a Depth3Vertex's inputs (the main pass;
 * the last, the material, with the water's level: four floats); otherwise
 * its position and material only (the shadow pass, three floats). */
static SDL_GPUGraphicsPipeline *make_mesh_pipeline(Depth3 *d, bool full, float slope_bias)
{
    const SDL_GPUVertexBufferDescription buffers[2] = {
        { .slot = 0, .pitch = sizeof(Depth3Vertex), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX },
        { .slot = 1, .pitch = INSTANCE_BYTES, .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE },
    };
    const SDL_GPUVertexElementFormat f3 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, f4 = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    SDL_GPUVertexAttribute a[4 + INSTANCE_ROWS];
    Uint32 n = 0;
    const Uint32 own[4] = { offsetof(Depth3Vertex, x), offsetof(Depth3Vertex, nx), offsetof(Depth3Vertex, r),
                            offsetof(Depth3Vertex, emissive) };
    for (Uint32 i = 0; i < 4; i++) {
        if (!full && (i == 1 || i == 2)) continue;   /* the shadow pass reads no normal and no colour */
        /* The material: emissive, pattern, see_through and, for the main pass, the water's level after them. */
        const SDL_GPUVertexElementFormat f = full && i == 3 ? f4 : f3;
        a[n] = (SDL_GPUVertexAttribute){ .location = n, .buffer_slot = 0, .format = f, .offset = own[i] };
        n++;
    }
    for (Uint32 row = 0; row < INSTANCE_ROWS; row++) {   /* the instance: five vec4s, 16 bytes apart */
        a[n] = (SDL_GPUVertexAttribute){ .location = n, .buffer_slot = 1, .format = f4, .offset = row * 4 * (Uint32)sizeof(float) };
        n++;
    }
    const SDL_GPUVertexInputState input = {
        .vertex_buffer_descriptions = buffers, .num_vertex_buffers = 2, .vertex_attributes = a, .num_vertex_attributes = n,
    };
    /* engine_depth3d_mesh.vert: no sampler, two blocks (Uniforms, Mesh); engine_shadow3d_mesh.vert:
     * no sampler, one block (Uniforms: mat4 sun_matrix). */
    if (full) return depth3_make_lit_pipeline(d, "engine_depth3d_mesh.vert.spv", 0, 2, &input);
    return depth3_make_shadow_pipeline(d, "engine_shadow3d_mesh.vert.spv", 0, 1, &input, slope_bias);
}

void depth3_mesh_shutdown(Depth3 *d)
{
    if (d->gpu != NULL) {
        if (d->mesh_pipeline != NULL) gpu_release_pipeline(d->gpu, d->mesh_pipeline);
        if (d->instance_buffer != NULL) gpu_release_buffer(d->gpu, d->instance_buffer);
        if (d->instance_transfer != NULL) gpu_release_transfer(d->gpu, d->instance_transfer);
    }
    depth3_mesh_lamps_release(d);   /* the lamps' tiles' copies, if a lamp ever reached one */
    SDL_free(d->instances);   /* SDL_free(NULL) is safe */
    d->mesh_pipeline = NULL;
    d->instance_buffer = NULL;
    d->instance_transfer = NULL;
    d->instances = NULL;
    d->instance_count = 0;
}

/* The pass's mesh objects, made on the first mesh. */
static bool enable_meshes(Depth3 *d)
{
    if (d->mesh_pipeline != NULL) return true;
    /* Room for every instance in every pass: each pass's are copied apart (culling). */
    const Uint32 bytes = DEPTH3_MAX_INSTANCES * INSTANCE_BYTES * DEPTH3_CULL_PASSES;
    const SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
    const SDL_GPUTransferBufferCreateInfo tb = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
    d->instance_buffer = gpu_create_buffer(d->gpu, &vb, "depth3.instances");   /* render/gpu_ledger.h: counted */
    d->instance_transfer = gpu_create_transfer(d->gpu, &tb, "depth3.instances");
    /* sizeof *d->instances: one entry's bytes (the pointer's type says which struct). */
    d->instances = SDL_malloc(DEPTH3_MAX_INSTANCES * sizeof *d->instances);
    d->mesh_pipeline = make_mesh_pipeline(d, true, 0.0f);
    if (d->instance_buffer == NULL || d->instance_transfer == NULL || d->instances == NULL || d->mesh_pipeline == NULL) {
        SDL_Log("depth3: the mesh set-up failed: %s", SDL_GetError());
        depth3_mesh_shutdown(d);
        return false;
    }
    return true;
}

void depth3_mesh_shadow_init(Depth3 *d, float slope_bias)
{
    if (d->mesh_pipeline == NULL || d->mesh_shadow_pipeline != NULL || d->mesh_shadow_failed) return;   /* no meshes, made, or tried */
    d->mesh_shadow_pipeline = make_mesh_pipeline(d, false, slope_bias);
    if (d->mesh_shadow_pipeline == NULL) {
        d->mesh_shadow_failed = true;   /* remembered: not tried (and not logged) again every frame */
        SDL_Log("depth3: the meshes' shadow pipeline could not be made: meshes cast no shadows");
    }
}

/* The sphere round 'm''s vertices ('v', 'n' of them: the CPU copy, or the
 * array a refill was given): centred in their box, as wide as the farthest. */
static void mesh_sphere(Depth3Mesh *m, const Depth3Vertex *vertices, Uint32 n)
{
    Vec3 lo = vec3(vertices[0].x, vertices[0].y, vertices[0].z), hi = lo;
    for (Uint32 i = 1; i < n; i++) {
        const Depth3Vertex *v = &vertices[i];
        lo = vec3(SDL_min(lo.x, v->x), SDL_min(lo.y, v->y), SDL_min(lo.z, v->z));
        hi = vec3(SDL_max(hi.x, v->x), SDL_max(hi.y, v->y), SDL_max(hi.z, v->z));
    }
    m->centre = vec3_scale(vec3_add(lo, hi), 0.5f);
    float far2 = 0.0f;
    for (Uint32 i = 0; i < n; i++) {
        const Vec3 to = vec3_sub(vec3(vertices[i].x, vertices[i].y, vertices[i].z), m->centre);
        far2 = SDL_max(far2, vec3_dot(to, to));
    }
    m->radius = SDL_sqrtf(far2) * 1.0001f + 1e-6f;   /* a hair wider: rounding never cuts a vertex */
}

float depth3_instance_bounds(const Depth3Mesh *m, const Depth3Instance *in, Vec3 *centre)
{
    return depth3_sphere_placed(m->centre, m->radius, in->pos, in->x, in->y, in->z, centre);
}

/* The checks every mesh's vertex count passes: whole triangles, 3 to the limit. */
static bool count_ok(Uint32 count)
{
    return count >= 3 && count % 3 == 0 && count <= DEPTH3_MAX_VERTICES;
}

/* Whether a room of 'capacity' vertices suits 'ix' (NULL: plain triangles). */
static bool room_ok(Uint32 capacity, const Depth3Indices *ix)
{
    if (ix == NULL) return count_ok(capacity);
    return ix->count >= 3 && capacity > ix->highest && capacity <= 65536u;
}

/* 'm' (zeroed first) with room for 'capacity' vertices, drawn through 'ix'
 * (NULL: plain triangles): its buffer on a pass with a GPU, its CPU copy
 * unless it is indexed on a GPU pass; numbered. Empty (count 0). False
 * (logged, 'm' zeroed) on bad arguments or a refusal. */
static bool make_room(Depth3Mesh *m, Depth3 *d, Uint32 capacity, const Depth3Indices *ix, SDL_GPUBufferUsageFlags usage)
{
    SDL_memset(m, 0, sizeof *m);
    if (d == NULL || !room_ok(capacity, ix)) {
        SDL_Log("depth3: a mesh needs whole triangles (3 to %d vertices), or more vertices than its numbers use; not %u",
                DEPTH3_MAX_VERTICES, (unsigned)capacity);
        return false;
    }
    const bool gpu = !d->collecting && d->gpu != NULL;
    if (gpu && ix != NULL && ix->buffer == NULL) {
        SDL_Log("depth3: an indexed mesh on a GPU pass needs numbers made on that pass");
        return false;
    }
    const size_t bytes = capacity * sizeof(Depth3Vertex);
    if (!gpu || ix == NULL) {   /* the CPU copy: the mesh itself headless, and kept for plain meshes */
        m->vertices = SDL_calloc(capacity, sizeof *m->vertices);   /* sizeof *m->vertices: one vertex */
        if (m->vertices == NULL) return false;
    }
    m->indices = ix;
    m->capacity = capacity;
    m->id = ++d->mesh_ids;   /* 1, 2, 3... in the order the game makes its meshes: the same every run */
    if (!gpu) return true;   /* headless: the CPU copy is the mesh */
    if (!enable_meshes(d)) {
        depth3_mesh_release(m);
        return false;
    }
    const SDL_GPUBufferCreateInfo info = { .usage = usage, .size = (Uint32)bytes };
    m->gpu = d->gpu;
    m->buffer = gpu_create_buffer(d->gpu, &info, "depth3.mesh");
    if (m->buffer == NULL) {
        SDL_Log("depth3: a mesh of %u vertices could not be made on the GPU: %s", (unsigned)capacity, SDL_GetError());
        depth3_mesh_release(m);
        return false;
    }
    return true;
}

bool depth3_mesh_init(Depth3Mesh *m, Depth3 *d, const Depth3Vertex *vertices, Uint32 count)
{
    if (vertices == NULL) {
        SDL_memset(m, 0, sizeof *m);
        SDL_Log("depth3: a mesh needs vertices");
        return false;
    }
    if (!make_room(m, d, count, NULL, SDL_GPU_BUFFERUSAGE_VERTEX)) return false;
    const size_t bytes = count * sizeof *vertices;
    SDL_memcpy(m->vertices, vertices, bytes);
    m->count = count;
    mesh_sphere(m, vertices, count);
    /* Not cycled: nothing has drawn from the new buffer yet. */
    if (m->buffer != NULL && !depth3_upload_buffer(d, m->buffer, 0, vertices, (Uint32)bytes, false)) {
        SDL_Log("depth3: a mesh of %u vertices could not go to the GPU: %s", (unsigned)count, SDL_GetError());
        depth3_mesh_release(m);
        return false;
    }
    return true;
}

bool depth3_mesh_init_room(Depth3Mesh *m, Depth3 *d, Uint32 capacity)
{
    return make_room(m, d, capacity, NULL, SDL_GPU_BUFFERUSAGE_VERTEX);
}

bool depth3_mesh_init_room_indexed(Depth3Mesh *m, Depth3 *d, Uint32 capacity, const Depth3Indices *ix)
{
    if (ix == NULL || ix->indices == NULL) {
        SDL_memset(m, 0, sizeof *m);
        SDL_Log("depth3: an indexed mesh needs its numbers");
        return false;
    }
    return make_room(m, d, capacity, ix, SDL_GPU_BUFFERUSAGE_VERTEX);
}

bool depth3_mesh_init_gpu_written(Depth3Mesh *m, Depth3 *d, Uint32 capacity, const Depth3Indices *ix, Vec3 centre,
                                  float radius)
{
    if (ix == NULL || ix->indices == NULL || !(radius > 0.0f)) {
        SDL_memset(m, 0, sizeof *m);
        SDL_Log("depth3: a GPU-written mesh needs its numbers and a sphere round it");
        return false;
    }
    /* A vertex buffer the compute stage may also read and write (render/gpu_compute.h binds it read-write). */
    const SDL_GPUBufferUsageFlags usage = SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                                          SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
    if (!make_room(m, d, capacity, ix, usage)) return false;
    m->count = capacity;   /* the shader writes them all */
    m->centre = centre;
    m->radius = radius;
    m->gpu_written = true;
    return true;
}

bool depth3_indices_init(Depth3Indices *ix, Depth3 *d, const Uint16 *indices, Uint32 count)
{
    SDL_memset(ix, 0, sizeof *ix);
    if (d == NULL || indices == NULL || count < 3 || count % 3 != 0 || count > DEPTH3_MAX_VERTICES) {
        SDL_Log("depth3: vertex numbers come three a triangle (3 to %d), not %u", DEPTH3_MAX_VERTICES, (unsigned)count);
        return false;
    }
    /* Room for an even count: the GPU copies whole 4-byte words, so the last one is padded with a 0. */
    const Uint32 padded = (count + 1u) & ~1u;
    ix->indices = SDL_calloc(padded, sizeof *ix->indices);
    if (ix->indices == NULL) return false;
    SDL_memcpy(ix->indices, indices, count * sizeof *indices);
    ix->count = count;
    for (Uint32 i = 0; i < count; i++) ix->highest = SDL_max(ix->highest, (Uint32)indices[i]);
    if (d->collecting || d->gpu == NULL) return true;
    const Uint32 bytes = padded * (Uint32)sizeof *ix->indices;
    const SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = bytes };
    ix->gpu = d->gpu;
    ix->buffer = gpu_create_buffer(d->gpu, &info, "depth3.indices");
    if (ix->buffer == NULL || !depth3_upload_buffer(d, ix->buffer, 0, ix->indices, bytes, false)) {
        SDL_Log("depth3: %u vertex numbers could not go to the GPU: %s", (unsigned)count, SDL_GetError());
        depth3_indices_release(ix);
        return false;
    }
    return true;
}

void depth3_indices_release(Depth3Indices *ix)
{
    if (ix->buffer != NULL && ix->gpu != NULL) gpu_release_buffer(ix->gpu, ix->buffer);
    SDL_free(ix->indices);
    SDL_memset(ix, 0, sizeof *ix);
}

/* Whether 'count' vertices may fill 'm'. */
static bool refill_ok(const Depth3Mesh *m, Uint32 count)
{
    if (m->capacity == 0 || count > m->capacity) return false;
    return m->indices != NULL ? count > m->indices->highest : count_ok(count);
}

bool depth3_mesh_refill(Depth3Mesh *m, Depth3 *d, const Depth3Vertex *vertices, Uint32 count)
{
    if (m == NULL || d == NULL || vertices == NULL || m->gpu_written || !refill_ok(m, count)) {
        SDL_Log("depth3: a refill needs a mesh not written on the GPU and 3 to %u vertices (whole triangles, or all its "
                "numbers use), not %u",
                m != NULL ? (unsigned)m->capacity : 0u, (unsigned)count);
        return false;
    }
    if (m->buffer != NULL && m->gpu != d->gpu) {
        SDL_Log("depth3: a mesh is refilled through the pass it was made on");
        return false;
    }
    m->refills++;   /* what its copies cast changed: the lamps' tiles that hold them are drawn again */
    const size_t bytes = count * sizeof *vertices;
    if (m->vertices != NULL) SDL_memcpy(m->vertices, vertices, bytes);
    m->count = count;
    mesh_sphere(m, vertices, count);
    /* Cycled: a frame still on the GPU may be drawing the old vertices. */
    if (m->buffer != NULL && !depth3_upload_buffer(d, m->buffer, 0, vertices, (Uint32)bytes, true)) {
        SDL_Log("depth3: a refill of %u vertices could not go to the GPU: %s", (unsigned)count, SDL_GetError());
        return false;
    }
    return true;
}

void depth3_mesh_set_anchored(Depth3Mesh *m, bool on)
{
    m->anchored = on;
}

void depth3_mesh_release(Depth3Mesh *m)
{
    if (m->buffer != NULL && m->gpu != NULL) gpu_release_buffer(m->gpu, m->buffer);   /* freed when the GPU is done with it */
    SDL_free(m->vertices);
    SDL_memset(m, 0, sizeof *m);
}

/* ---- Each frame ------------------------------------------------------------------- */

/* The moved vertices into a collecting pass's array: all or none. */
static void collect_instance(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in, const Depth3InstanceLook *look)
{
    const Uint32 n = m->indices != NULL ? m->indices->count : m->count;   /* an indexed mesh: its triangles written out */
    if (d->vertices == NULL || m->vertices == NULL || d->count + n > d->capacity) {
        d->dropped += n;
        return;
    }
    for (Uint32 i = 0; i < n; i++) {
        const Uint32 at = m->indices != NULL ? m->indices->indices[i] : i;
        d->vertices[d->count++] = depth3_instance_vertex_look(in, look, &m->vertices[at]);
    }
}

static void set4(float *out, Vec3 v, float w)
{
    out[0] = v.x; out[1] = v.y; out[2] = v.z; out[3] = w;
}

/* The five rows of an instance and its look (NULL: none), as the GPU reads them. */
static void pack_instance(float *gpu, const Depth3Instance *in, const Depth3InstanceLook *look)
{
    set4(&gpu[0], in->pos, in->glow);
    set4(&gpu[4], in->x, in->tint.r);
    set4(&gpu[8], in->y, in->tint.g);
    set4(&gpu[12], in->z, in->tint.b);
    /* The fifth row: the look's glow colour and see-through (zero: none). */
    if (look != NULL) {
        set4(&gpu[16], vec3(look->glow_color.r, look->glow_color.g, look->glow_color.b), look->see_through);
    } else {
        set4(&gpu[16], vec3(0.0f, 0.0f, 0.0f), 0.0f);
    }
}

Depth3GpuInstance depth3_gpu_instance(const Depth3Instance *in, const Depth3InstanceLook *look)
{
    Depth3GpuInstance out;
    pack_instance(&out.pos[0], in, look);   /* the struct is twenty floats in a row (its _Static_assert) */
    return out;
}

void depth3_mesh_draw(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in)
{
    depth3_mesh_draw_reach_look(d, m, in, NULL, NULL);
}

void depth3_mesh_draw_reach(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in, const Depth3Reach *reach)
{
    depth3_mesh_draw_reach_look(d, m, in, reach, NULL);
}

void depth3_mesh_draw_look(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in, const Depth3InstanceLook *look)
{
    depth3_mesh_draw_reach_look(d, m, in, NULL, look);
}

/* One copy into the frame's list: 'reach' (culling, may be NULL) and 'look'
 * (glow colour and see-through, may be NULL) are both copied. */
void depth3_mesh_draw_reach_look(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in, const Depth3Reach *reach,
                                 const Depth3InstanceLook *look)
{
    if (!d->in_frame || m->count == 0) {
        d->instances_dropped++;
        return;
    }
    if (d->collecting) {
        const Uint32 before = d->count;
        collect_instance(d, m, in, look);
        if (m->anchored && d->count > before) d->instances_anchored++;   /* written, not dropped */
        return;
    }
    if (m->buffer == NULL || d->instances == NULL || d->instance_count >= DEPTH3_MAX_INSTANCES) {
        d->instances_dropped++;
        return;
    }
    if (m->anchored) d->instances_anchored++;
    Depth3InstanceItem *item = &d->instances[d->instance_count];
    item->mesh = m;
    item->order = d->instance_count++;
    item->casts = d->cast_end == UINT32_MAX ? 1u : 0u;   /* no depth3_end_casters yet: it casts */
    Vec3 centre;
    item->sphere[3] = depth3_instance_bounds(m, in, &centre);
    item->sphere[0] = centre.x; item->sphere[1] = centre.y; item->sphere[2] = centre.z;
    item->reach = reach != NULL ? *reach : (Depth3Reach){ 0.0f, 0.0f };
    pack_instance(item->gpu, in, look);
}

/* Two meshes' order in the sorted list. What matters to the drawing is only
 * that one mesh's copies end up side by side; WHICH mesh comes first decides
 * who wins where two meshes' faces lie in the same plane, so it must not
 * depend on where the allocator put them (that differs from run to run, and
 * two captures of one scene would differ). */
int depth3_mesh_order(const Depth3Mesh *a, const Depth3Mesh *b)
{
    if (a == b) return 0;
    if (a->id != b->id) return a->id < b->id ? -1 : 1;
    /* Two different structs with one id: meshes of two passes, or a struct
     * that was copied. Their addresses still keep each one's copies together. */
    return (uintptr_t)a < (uintptr_t)b ? -1 : 1;
}

/* The sort's order: by mesh, casting first, then as they were added. */
static int compare_items(const void *pa, const void *pb)
{
    const Depth3InstanceItem *a = pa, *b = pb;
    const int by_mesh = depth3_mesh_order(a->mesh, b->mesh);
    if (by_mesh != 0) return by_mesh;
    if (a->casts != b->casts) return a->casts > b->casts ? -1 : 1;
    return a->order < b->order ? -1 : (a->order > b->order ? 1 : 0);
}

/* Which passes each entry is drawn in (item->passes), and the counts. */
static void cull_items(Depth3 *d)
{
    Depth3Cull *c = &d->cull;
    const bool skip = (c->skip & RENDERER_SKIP_MESHES) != 0;
    for (Uint32 i = 0; i < d->instance_count; i++) {
        Depth3InstanceItem *it = &d->instances[i];
        const Vec3 centre = vec3(it->sphere[0], it->sphere[1], it->sphere[2]);
        it->passes = 0u;
        if (!skip && depth3_cull_reach(c, centre, it->sphere[3], it->reach.max_distance, it->reach.min_pixels)) {
            it->passes = depth3_cull_sphere(c, centre, it->sphere[3], it->casts != 0);
        }
    }
}

void depth3_mesh_upload(Depth3 *d, SDL_GPUCopyPass *copy)
{
    depth3_mesh_gpu_cull(d);   /* the GPU-written runs: which passes (depth3d_mesh_gpu.c) */
    if (d->instance_count == 0) return;
    sort_array(d->instances, d->instance_count, sizeof *d->instances, compare_items);   /* core/sort.h: SDL_qsort would allocate */
    cull_items(d);
    /* cycle = true: last frame's instances may still be read by the GPU. */
    float *dst = SDL_MapGPUTransferBuffer(d->gpu, d->instance_transfer, true);
    if (dst == NULL) {
        SDL_Log("depth3: the instances could not be mapped: %s", SDL_GetError());
        d->instance_count = 0;   /* none drawn this frame */
        return;
    }
    /* Each pass's entries, one pass after another. */
    Uint32 written = 0, per_pass[DEPTH3_CULL_PASSES] = { 0 };
    for (int p = 0; p < DEPTH3_CULL_PASSES; p++) {
        d->cull.pass_first[p] = written;
        for (Uint32 i = 0; i < d->instance_count; i++) {
            if ((d->instances[i].passes & (1u << p)) == 0) continue;
            SDL_memcpy(dst + (size_t)written * INSTANCE_FLOATS, d->instances[i].gpu, INSTANCE_BYTES);
            written++;
        }
        per_pass[p] = written - d->cull.pass_first[p];
    }
    SDL_UnmapGPUTransferBuffer(d->gpu, d->instance_transfer);
    d->cull.counts.instances = d->instance_count;
    d->cull.counts.instances_main = per_pass[0];
    for (int p = 1; p < DEPTH3_CULL_PASSES; p++) d->cull.counts.instances_shadow += per_pass[p];
    if (written == 0) return;
    const SDL_GPUTransferBufferLocation src = { .transfer_buffer = d->instance_transfer, .offset = 0 };
    const SDL_GPUBufferRegion region = { .buffer = d->instance_buffer, .offset = 0, .size = written * INSTANCE_BYTES };
    SDL_UploadToGPUBuffer(copy, &src, &region, true);
}

/* One instanced draw per mesh, of its entries with the pass 'bit' (they lie
 * side by side in 'buffer', from entry 'first', in the list's order: the
 * pass's part of the instance buffer, or the lamps' tiles' own buffer).
 * 'lit_cmd': the lit pass's command buffer, to push each mesh's block 'Mesh'
 * (its anchored flag) before its draw; NULL in the shadow pass (no such block). */
static void draw_runs(const Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *lit_cmd, Uint32 bit,
                      SDL_GPUBuffer *buffer, Uint32 first)
{
    Uint32 at = first;   /* the buffer entry of the next one drawn */
    Uint32 i = 0;
    while (i < d->instance_count) {
        const Depth3Mesh *mesh = d->instances[i].mesh;
        Uint32 n = 0;
        for (; i < d->instance_count && d->instances[i].mesh == mesh; i++) {
            if ((d->instances[i].passes & bit) != 0) n++;
        }
        if (n == 0) continue;
        const SDL_GPUBufferBinding bindings[2] = {
            { .buffer = mesh->buffer, .offset = 0 },
            { .buffer = buffer, .offset = at * INSTANCE_BYTES },   /* the run's first instance */
        };
        SDL_BindGPUVertexBuffers(pass, 0, bindings, 2);
        if (lit_cmd != NULL) {
            const Depth3MeshUniforms mu = { { mesh->anchored ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f } };
            SDL_PushGPUVertexUniformData(lit_cmd, 1, &mu, sizeof mu);   /* slot 1: block Mesh */
        }
        if (mesh->indices != NULL && mesh->indices->buffer != NULL) {
            /* Through its numbers: each vertex shaded once, however many triangles share it. */
            const SDL_GPUBufferBinding numbers = { .buffer = mesh->indices->buffer, .offset = 0 };
            SDL_BindGPUIndexBuffer(pass, &numbers, SDL_GPU_INDEXELEMENTSIZE_16BIT);
            SDL_DrawGPUIndexedPrimitives(pass, mesh->indices->count, n, 0, 0, 0);
        } else {
            SDL_DrawGPUPrimitives(pass, mesh->count, n, 0, 0);
        }
        at += n;
    }
}

void depth3_mesh_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix,
                             int cascade)
{
    if ((d->instance_count == 0 && d->gpu_run_count == 0) || d->mesh_shadow_pipeline == NULL) return;
    SDL_BindGPUGraphicsPipeline(pass, d->mesh_shadow_pipeline);
    SDL_PushGPUVertexUniformData(cmd, 0, sun_matrix, 16 * sizeof(float));
    draw_runs(d, pass, NULL, 2u << cascade, d->instance_buffer, d->cull.pass_first[1 + cascade]);
    depth3_mesh_gpu_draw(d, pass, NULL, 1 + cascade);
}

void depth3_mesh_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                          const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu)
{
    if ((d->instance_count == 0 && d->gpu_run_count == 0) || d->mesh_pipeline == NULL) return;
    SDL_BindGPUGraphicsPipeline(pass, d->mesh_pipeline);
    depth3_bind_lit(d, pass, cmd, vu, fu);
    draw_runs(d, pass, cmd, 1u, d->instance_buffer, d->cull.pass_first[0]);
    depth3_mesh_gpu_draw(d, pass, cmd, 0);
}

/* ---- Into the lamps' tiles (render3d/depth3d_lamp_shadow_internal.h) -------------------------------- */

void depth3_mesh_lamps_release(Depth3 *d)
{
    if (d->gpu != NULL) {
        if (d->lamp_instance_buffer != NULL) gpu_release_buffer(d->gpu, d->lamp_instance_buffer);
        if (d->lamp_instance_transfer != NULL) gpu_release_transfer(d->gpu, d->lamp_instance_transfer);
    }
    d->lamp_instance_buffer = NULL;
    d->lamp_instance_transfer = NULL;
    d->lamp_instance_count = 0;
}

/* Each copy with the lamp bit folded into the signatures of the lamps it
 * reaches (its mesh, the mesh's refills and the copy's 80 bytes: all the
 * shadow pass reads of it), or marked moving when a compute shader writes its
 * mesh; returns how many have the bit. */
static Uint32 fold_lamp_copies(Depth3 *d)
{
    Uint32 n = 0;
    for (Uint32 i = 0; i < d->instance_count; i++) {
        const Depth3InstanceItem *it = &d->instances[i];
        if ((it->passes & DEPTH3_CULL_LAMP_BIT) == 0) continue;
        const Vec3 centre = vec3(it->sphere[0], it->sphere[1], it->sphere[2]);
        if (it->mesh->gpu_written) {
            depth3_lamp_shadow_moving(d, centre, it->sphere[3]);
        } else {
            const Uint32 who[2] = { it->mesh->id, it->mesh->refills };
            const Uint64 h = depth3_lamp_shadow_hash(who, sizeof who, 0x6d657368ull);   /* "mesh" */
            depth3_lamp_shadow_fold(d, centre, it->sphere[3], depth3_lamp_shadow_hash(it->gpu, INSTANCE_BYTES, h));
        }
        n++;
    }
    return n;
}

void depth3_mesh_upload_lamps(Depth3 *d, SDL_GPUCopyPass *copy)
{
    d->lamp_instance_count = 0;
    if (d->instance_count == 0 || d->instances == NULL || d->cull.lamp_count == 0) return;
    const Uint32 n = fold_lamp_copies(d);
    if (n == 0) return;
    if (d->lamp_instance_buffer == NULL) {   /* made by the first casting lamp that reaches a copy */
        const Uint32 bytes = DEPTH3_MAX_INSTANCES * INSTANCE_BYTES;
        const SDL_GPUBufferCreateInfo vb = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
        const SDL_GPUTransferBufferCreateInfo tb = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
        d->lamp_instance_buffer = gpu_create_buffer(d->gpu, &vb, "depth3.lamp_instances");
        d->lamp_instance_transfer = gpu_create_transfer(d->gpu, &tb, "depth3.lamp_instances");
        if (d->lamp_instance_buffer == NULL || d->lamp_instance_transfer == NULL) {
            SDL_Log("depth3: the lamps' copies could not be made: %s", SDL_GetError());
            depth3_mesh_lamps_release(d);
            return;
        }
    }
    float *dst = SDL_MapGPUTransferBuffer(d->gpu, d->lamp_instance_transfer, true);   /* cycled: last frame's may be read */
    if (dst == NULL) return;
    Uint32 written = 0;
    for (Uint32 i = 0; i < d->instance_count; i++) {
        if ((d->instances[i].passes & DEPTH3_CULL_LAMP_BIT) == 0) continue;
        SDL_memcpy(dst + (size_t)written * INSTANCE_FLOATS, d->instances[i].gpu, INSTANCE_BYTES);
        written++;
    }
    SDL_UnmapGPUTransferBuffer(d->gpu, d->lamp_instance_transfer);
    const SDL_GPUTransferBufferLocation src = { .transfer_buffer = d->lamp_instance_transfer, .offset = 0 };
    const SDL_GPUBufferRegion region = { .buffer = d->lamp_instance_buffer, .offset = 0, .size = written * INSTANCE_BYTES };
    SDL_UploadToGPUBuffer(copy, &src, &region, true);
    d->lamp_instance_count = written;
}

void depth3_mesh_draw_lamp_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *matrix)
{
    if ((d->lamp_instance_count == 0 && d->gpu_run_count == 0) || d->mesh_shadow_pipeline == NULL) return;
    SDL_BindGPUGraphicsPipeline(pass, d->mesh_shadow_pipeline);
    SDL_PushGPUVertexUniformData(cmd, 0, matrix, 16 * sizeof(float));
    if (d->lamp_instance_count > 0) draw_runs(d, pass, NULL, DEPTH3_CULL_LAMP_BIT, d->lamp_instance_buffer, 0);
    depth3_mesh_gpu_draw(d, pass, NULL, DEPTH3_CULL_PASSES);   /* bit DEPTH3_CULL_PASSES: the lamp bit */
}
