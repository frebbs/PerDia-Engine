/* =============================================================================
 * render3d/depth3d_blocks_draw.c: a block world's frame in the lit pass
 *                                 (see depth3d_blocks.h, depth3d_blocks_internal.h)
 *
 * The hooks depth3_end calls: the sections culled into this frame's lists
 * (depth3_blocks_prepare), the frame's uploads (depth3_blocks_upload), and the
 * draws of the main pass, the shadow maps, the lamps' tiles and the blended
 * sub-pass. Every draw is one indirect call over a list (the clear one in the
 * pieces the blended quads and volumes cut it into).
 *
 * THE LOOKS a kind sends the GPU, BLOCK3_GPU_KIND_ROWS vec4s (block_kind_rows
 * in engine_depth3d_block.vert): three LOOKS of BLOCK3_GPU_LOOK_ROWS each, one
 * for each Block3FaceGroup (side, top, bottom: block3_face_look, so a group
 * not given repeats the main look and the shader never asks whether it was
 * given), each:
 *     0: its colour (rgb) and opacity (a: a CLEAR kind's, 1 for the rest)
 *     1: its second colour (rgb) and glow
 *     2: its pattern, the kind's cut (0 none, 1 leaves, 2 a frame, 3 a
 *        grating, 4 a plant), what its state bits mean (Block3StateUse), and
 *        flags: 1 the kind casts a shadow, 2 no line between its cells (a
 *        liquid), 4 it has a second colour (a FACING kind's swapped ends
 *        keep the main look's answer)
 *     3: its shaded edge: x its width (a share of the cell, clamped to 0 ..
 *        0.5; 0 none, and always 0 for a liquid or a plant, so the shader
 *        need not ask), y how much lighter and darker (0 .. 1; Block3FaceLook,
 *        "A SHADED EDGE" in physics/block3d_kinds.h); z and w reserved for
 *        B11's picture layers (0)
 * The cut, the state's use and the shadow are the kind's, the same in all
 * three (the shadow shader reads the first look only).
 * ============================================================================= */
#include "render3d/depth3d_blocks.h"
#include "render3d/depth3d_blocks_internal.h"
#include "render3d/depth3d_internal.h"
#include "render3d/depth3d_lamp_shadow.h"
#include "render3d/depth3d_lamp_shadow_internal.h"   /* depth3_lamp_shadow_fold */
#include "render/gpu_ledger.h"

enum { CUT_NONE = 0, CUT_LEAVES = 1, CUT_FRAME = 2, CUT_GRATING = 3, CUT_PLANT = 4 };

/* A glow above this casts no shadow (as the pass's rule for glowing faces: a lamp block would hide its lamp). */
static const float NO_CAST_GLOW = 0.5f;
/* Half a section's diagonal: the sphere round a section, for the lamps' signatures. */
static const float SECTION_RADIUS = 13.857f;

/* ---- The looks ----------------------------------------------------------------------------------------- */

static float cut_of(const Block3Kind *k)
{
    if (k->sight != BLOCK3_SIGHT_CUTOUT) return CUT_NONE;
    if ((k->flags & BLOCK3_SOLID) == 0) return CUT_PLANT;
    if (k->look.pattern == DEPTH3_PATTERN_GLASS) return CUT_FRAME;
    if (k->look.pattern == DEPTH3_PATTERN_GRATING) return CUT_GRATING;
    return CUT_LEAVES;
}

/* True when 'c' is not black (a second colour given). */
static bool coloured(Color c) { return SDL_max(c.r, SDL_max(c.g, c.b)) > 0.0f; }

/* Whether 'kind' casts a shadow: opaque or cutout, and none of its three looks glowing above NO_CAST_GLOW. */
static bool casts_of(const Block3Kind *kind)
{
    if (kind->sight != BLOCK3_SIGHT_OPAQUE && kind->sight != BLOCK3_SIGHT_CUTOUT) return false;
    for (int g = 0; g < BLOCK3_FACE_GROUPS; g++) {
        if (block3_face_look(kind, (Block3FaceGroup)g).glow > NO_CAST_GLOW) return false;
    }
    return true;
}

/* Writes the kinds' looks into 'rows' (kind_count x BLOCK3_GPU_KIND_ROWS vec4s). */
static void write_looks(const struct Depth3BlockPass *p, float *rows)
{
    for (Uint32 k = 0; k < p->kind_count; k++) {
        const Block3Kind *kind = &p->kinds[k];
        const bool clear = kind->sight == BLOCK3_SIGHT_CLEAR;
        const Uint32 flags = (casts_of(kind) ? 1u : 0u) | ((kind->flags & BLOCK3_LIQUID) != 0 ? 2u : 0u);
        for (int g = 0; g < BLOCK3_FACE_GROUPS; g++) {
            const Block3FaceLook l = block3_face_look(kind, (Block3FaceGroup)g);
            /* "Has a second colour" is the given look's own, or for the main look the kind's (before a FACING
             * kind's ends swapped it), as the shader worked it out before there were looks a face. */
            const Block3FaceLook *own = g == BLOCK3_FACES_TOP ? &kind->look.top : g == BLOCK3_FACES_BOTTOM ? &kind->look.bottom
                                                                                                          : &kind->look.side;
            const bool own_used = block3_face_look_given(own) && !block3_mesh_is_plant(kind);
            const bool headed = coloured(own_used ? own->second : kind->look.second);
            /* The shaded edge: none on a liquid (it draws no line between its cells either) or a plant. */
            const bool edged = (kind->flags & BLOCK3_LIQUID) == 0 && !block3_mesh_is_plant(kind);
            const float edge_width = edged ? SDL_clamp(l.edge_width, 0.0f, 0.5f) : 0.0f;
            const float row[BLOCK3_GPU_LOOK_ROWS * 4] = {
                l.colour.r, l.colour.g, l.colour.b, clear ? SDL_clamp(l.colour.a, 0.0f, 1.0f) : 1.0f,
                l.second.r, l.second.g, l.second.b, l.glow,
                (float)l.pattern, cut_of(kind), (float)kind->state_use, (float)(flags | (headed ? 4u : 0u)),
                edge_width > 0.0f ? edge_width : 0.0f, SDL_clamp(l.edge_light, 0.0f, 1.0f), 0.0f, 0.0f,
            };
            SDL_memcpy(&rows[(k * BLOCK3_GPU_KIND_ROWS + (Uint32)g * BLOCK3_GPU_LOOK_ROWS) * 4u], row, sizeof row);
        }
    }
}

/* The looks into their transfer (the buffers made again for more kinds). False (logged) on failure. */
static bool prepare_looks(Depth3 *d, struct Depth3BlockPass *p)
{
    const Uint32 bytes = p->kind_count * BLOCK3_GPU_KIND_ROWS * 16u;
    if (p->looks == NULL || p->looks_kinds < p->kind_count) {
        gpu_release_buffer(d->gpu, p->looks);
        gpu_release_transfer(d->gpu, p->look_upload);
        const SDL_GPUBufferCreateInfo b = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = bytes };
        const SDL_GPUTransferBufferCreateInfo t = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
        p->looks = gpu_create_buffer(d->gpu, &b, "depth3.blocks");
        p->look_upload = gpu_create_transfer(d->gpu, &t, "depth3.blocks");
        p->looks_kinds = p->looks != NULL && p->look_upload != NULL ? p->kind_count : 0;
        if (p->looks_kinds == 0) {
            SDL_Log("depth3: the block world's looks could not be made: %s", SDL_GetError());
            return false;
        }
    }
    float *rows = SDL_MapGPUTransferBuffer(d->gpu, p->look_upload, true);
    if (rows == NULL) return false;
    write_looks(p, rows);
    SDL_UnmapGPUTransferBuffer(d->gpu, p->look_upload);
    return true;
}

/* ---- The frame's lists ------------------------------------------------------------------------------------ */

/* Appends the command drawing run 'run' of mesh 'index' to list 'list'. */
static void add_command(struct Depth3BlockPass *p, int list, Uint32 index, int run)
{
    const Depth3BlockMesh *m = &p->meshes[index];
    Uint32 before = 0;
    for (int r = 0; r < run; r++) before += m->quads[r];
    SDL_GPUIndexedIndirectDrawCommand *c = &p->cmds[(size_t)list * p->config.max_meshes + p->list_count[list]++];
    c->num_indices = m->quads[run] * 6u;
    c->num_instances = 1;
    c->first_index = 0;
    c->vertex_offset = (Sint32)(m->first + before * 4u);
    c->first_instance = index;   /* its place: the instance-rate attribute's entry 'index' */
}

/* The opaque and cutout runs of mesh 'index' into lists 'opaque' and 'opaque + 1'. */
static void add_casting(struct Depth3BlockPass *p, int opaque, Uint32 index)
{
    if (p->meshes[index].quads[BLOCK3_MESH_OPAQUE] > 0) add_command(p, opaque, index, BLOCK3_MESH_OPAQUE);
    if (p->meshes[index].quads[BLOCK3_MESH_CUTOUT] > 0) add_command(p, opaque + 1, index, BLOCK3_MESH_CUTOUT);
}

/* The clear sections far to near (squared distance, then number: the same order every run). */
static void sort_clear(struct Depth3BlockPass *p, Uint32 count)
{
    for (Uint32 i = 1; i < count; i++) {   /* insertion: few, and nearly in order from the frame before */
        const Uint32 o = p->clear_order[i];
        const float d2 = p->clear_distance2[i];
        Uint32 j = i;
        while (j > 0 && (p->clear_distance2[j - 1] < d2 || (p->clear_distance2[j - 1] == d2 && p->clear_order[j - 1] > o))) {
            p->clear_order[j] = p->clear_order[j - 1];
            p->clear_distance2[j] = p->clear_distance2[j - 1];
            j--;
        }
        p->clear_order[j] = o;
        p->clear_distance2[j] = d2;
    }
}

/* Whether a sphere meets a casting lamp's sphere of reach (depth3d_cull.c's rule for DEPTH3_CULL_LAMP_BIT,
 * which depth3_cull_box leaves out). */
static bool in_lamp_reach(const Depth3Cull *c, Vec3 centre, float radius)
{
    for (int k = 0; k < c->lamp_count; k++) {
        const float *s = c->lamp[k];
        const float dx = centre.x - s[0], dy = centre.y - s[1], dz = centre.z - s[2], reach = radius + s[3];
        if (dx * dx + dy * dy + dz * dz <= reach * reach) return true;
    }
    return false;
}

/* Mesh 'index' culled (depth3_cull_box: the view, the shadow maps; and the casting lamps) into the lists; a
 * mesh in a casting lamp's reach folded into its signature. Its counts added to the stats. */
static void cull_mesh(Depth3 *d, struct Depth3BlockPass *p, Uint32 index, Uint32 *clear_count)
{
    const Depth3BlockMesh *m = &p->meshes[index];
    const Vec3 lo = depth3_blocks_place(p, m), hi = vec3_add(lo, vec3(16.0f, 16.0f, 16.0f));
    const bool casts = m->quads[BLOCK3_MESH_OPAQUE] + m->quads[BLOCK3_MESH_CUTOUT] > 0;
    const Vec3 centre = vec3_add(lo, vec3(8.0f, 8.0f, 8.0f));
    Uint32 bits = depth3_cull_box(&d->cull, lo, hi, casts);
    if (casts && in_lamp_reach(&d->cull, centre, SECTION_RADIUS)) bits |= DEPTH3_CULL_LAMP_BIT;
    if ((bits & 1u) != 0 && (p->skip & 1u) == 0) add_casting(p, BLOCK3_LIST_MAIN_OPAQUE, index);
    if ((bits & 1u) != 0 && (p->skip & 4u) == 0 && m->quads[BLOCK3_MESH_CLEAR] > 0) {
        const Vec3 e = vec3_sub(centre, d->cull.eye);
        p->clear_order[*clear_count] = index;
        p->clear_distance2[(*clear_count)++] = vec3_dot(e, e);
    }
    if ((p->skip & 2u) == 0 && casts) {
        if ((bits & 2u) != 0) add_casting(p, BLOCK3_LIST_SUN0_OPAQUE, index);
        if ((bits & 4u) != 0) add_casting(p, BLOCK3_LIST_SUN1_OPAQUE, index);
        if ((bits & DEPTH3_CULL_LAMP_BIT) != 0) {
            add_casting(p, BLOCK3_LIST_LAMP_OPAQUE, index);
            const Uint32 who[6] = { (Uint32)m->cx, (Uint32)m->cz, (Uint32)m->sy, m->generation, m->quads[0], m->quads[1] };
            depth3_lamp_shadow_fold(d, centre, SECTION_RADIUS, depth3_lamp_shadow_hash(who, sizeof who, 0x626c6f636bull));   /* "block" */
        }
    }
    for (int r = 0; r < BLOCK3_MESH_OUTPUTS; r++) p->stats.quads[r] += m->quads[r];
    p->stats.faces += m->faces;
}

void depth3_blocks_begin(Depth3 *d)
{
    if (d->blocks != NULL) d->blocks->active = false;
}

void depth3_blocks_prepare(Depth3 *d)
{
    struct Depth3BlockPass *p = d->blocks;
    if (p == NULL) return;
    p->lists_ready = false;
    p->clear_drawn = 0;
    p->stats.draw_calls = 0;
    if (!p->active || p->pool == NULL) return;
    if (p->looks_stale && !prepare_looks(d, p)) return;
    SDL_zeroa(p->list_count);
    SDL_zeroa(p->stats.quads);
    p->stats.faces = 0;
    Uint32 clear = 0;
    for (Uint32 i = 0; i < p->mesh_high; i++) {
        if (p->meshes[i].live) cull_mesh(d, p, i, &clear);
    }
    sort_clear(p, clear);
    for (Uint32 i = 0; i < clear; i++) add_command(p, BLOCK3_LIST_CLEAR, p->clear_order[i], BLOCK3_MESH_CLEAR);
    Uint32 total = 0;
    for (int l = 0; l < BLOCK3_LISTS; l++) {
        p->list_first[l] = total;
        total += p->list_count[l];
    }
    p->stats.meshes = p->live_meshes;
    p->stats.draws[0] = p->list_count[BLOCK3_LIST_MAIN_OPAQUE] + p->list_count[BLOCK3_LIST_MAIN_CUTOUT];
    p->stats.draws[1] = p->list_count[BLOCK3_LIST_SUN0_OPAQUE] + p->list_count[BLOCK3_LIST_SUN0_CUTOUT] +
                        p->list_count[BLOCK3_LIST_SUN1_OPAQUE] + p->list_count[BLOCK3_LIST_SUN1_CUTOUT];
    p->stats.draws[2] = p->list_count[BLOCK3_LIST_LAMP_OPAQUE] + p->list_count[BLOCK3_LIST_LAMP_CUTOUT];
    p->stats.draws[3] = p->list_count[BLOCK3_LIST_CLEAR];
    p->stats.pool_bytes = (Uint64)p->pool_used * BLOCK3_POOL_BLOCK_BYTES;
    p->stats.pool_capacity = (Uint64)p->pool_blocks * BLOCK3_POOL_BLOCK_BYTES;
    p->stats.gpu_bytes = p->stats.pool_capacity + (Uint64)BLOCK3_MESH_MAX_QUADS * 24u + (Uint64)p->config.max_meshes * 16u +
                         (Uint64)BLOCK3_LISTS * p->config.max_meshes * BLOCK3_INDIRECT_BYTES + (Uint64)p->looks_kinds * BLOCK3_GPU_KIND_ROWS * 16u;
    if (total == 0) return;
    SDL_GPUIndexedIndirectDrawCommand *dst = SDL_MapGPUTransferBuffer(d->gpu, p->list_upload, true);   /* cycled */
    if (dst == NULL) return;
    for (int l = 0; l < BLOCK3_LISTS; l++) {
        SDL_memcpy(dst + p->list_first[l], &p->cmds[(size_t)l * p->config.max_meshes], p->list_count[l] * sizeof *dst);
    }
    SDL_UnmapGPUTransferBuffer(d->gpu, p->list_upload);
    p->lists_ready = true;
}

bool depth3_blocks_pending(const Depth3 *d)
{
    const struct Depth3BlockPass *p = d->blocks;
    return p != NULL && p->active && (p->copy_count > 0 || p->lists_ready || (p->looks_stale && p->looks_kinds > 0));
}

void depth3_blocks_upload(Depth3 *d, SDL_GPUCopyPass *copy)
{
    struct Depth3BlockPass *p = d->blocks;
    if (p == NULL || !p->active) return;
    for (Uint32 i = 0; i < p->copy_count; i++) {
        const Depth3BlockCopy *c = &p->copies[i];
        const SDL_GPUTransferBufferLocation src = { .transfer_buffer = p->upload, .offset = c->src };
        const SDL_GPUBufferRegion dst = { .buffer = c->places ? p->places : p->pool, .offset = c->dst, .size = c->bytes };
        if (c->bytes > 0) SDL_UploadToGPUBuffer(copy, &src, &dst, false);   /* not cycled: the rest of the pool stays */
    }
    p->copy_count = 0;
    p->place_count = 0;
    if (p->looks_stale && p->looks_kinds > 0) {
        const SDL_GPUTransferBufferLocation src = { .transfer_buffer = p->look_upload, .offset = 0 };
        const SDL_GPUBufferRegion dst = { .buffer = p->looks, .offset = 0, .size = p->kind_count * BLOCK3_GPU_KIND_ROWS * 16u };
        SDL_UploadToGPUBuffer(copy, &src, &dst, false);
        p->looks_stale = false;
    }
    if (p->lists_ready) {
        Uint32 total = 0;
        for (int l = 0; l < BLOCK3_LISTS; l++) total += p->list_count[l];
        const SDL_GPUTransferBufferLocation src = { .transfer_buffer = p->list_upload, .offset = 0 };
        const SDL_GPUBufferRegion dst = { .buffer = p->lists, .offset = 0, .size = total * BLOCK3_INDIRECT_BYTES };
        SDL_UploadToGPUBuffer(copy, &src, &dst, true);   /* the whole used part, written each frame: cycled */
    }
}

/* ---- Draws ---------------------------------------------------------------------------------------------- */

bool depth3_blocks_any(const Depth3 *d)
{
    const struct Depth3BlockPass *p = d->blocks;
    return p != NULL && p->active && p->lists_ready && p->looks_kinds > 0;
}

bool depth3_blocks_casts(const Depth3 *d)
{
    const struct Depth3BlockPass *p = d->blocks;
    return depth3_blocks_any(d) && p->shadow[0] != NULL && p->stats.draws[1] + p->stats.draws[2] > 0;
}

bool depth3_blocks_clear_any(const Depth3 *d)
{
    return depth3_blocks_any(d) && d->blocks->list_count[BLOCK3_LIST_CLEAR] > 0;
}

/* Binds 'pipeline' with the pool, the places, the indices and the looks. */
static void bind(const struct Depth3BlockPass *p, SDL_GPURenderPass *pass, SDL_GPUGraphicsPipeline *pipeline)
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    const SDL_GPUBufferBinding vertices[2] = { { .buffer = p->pool, .offset = 0 }, { .buffer = p->places, .offset = 0 } };
    SDL_BindGPUVertexBuffers(pass, 0, vertices, 2);
    const SDL_GPUBufferBinding indices = { .buffer = p->indices, .offset = 0 };
    SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_GPUBuffer *looks = p->looks;
    SDL_BindGPUVertexStorageBuffers(pass, 0, &looks, 1);
}

/* The block 'Block' of engine_depth3d_block.vert and engine_shadow3d_block.vert (their second): x the sky term's factor
 * (depth3_blocks_set_daylight), yzw the origin wrapped into the patterns' period (the vertex shaders place a pattern by it). */
static void push_block(const struct Depth3BlockPass *p, SDL_GPUCommandBuffer *cmd)
{
    float row[4] = { p->sky_scale, 0.0f, 0.0f, 0.0f };
    block3_origin_look(p->origin, row + 1);   /* yzw: the origin wrapped into the patterns' period (whole numbers) */
    SDL_PushGPUVertexUniformData(cmd, 1, row, sizeof row);
}

/* List 'list' drawn ('count' of its commands from 'from'), with the pipeline bound. */
static void draw_list(struct Depth3BlockPass *p, SDL_GPURenderPass *pass, int list, Uint32 from, Uint32 count)
{
    if (count == 0) return;
    SDL_DrawGPUIndexedPrimitivesIndirect(pass, p->lists, (p->list_first[list] + from) * BLOCK3_INDIRECT_BYTES, count);
    p->stats.draw_calls++;
}

void depth3_blocks_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                            const Depth3FragmentUniforms *fu)
{
    struct Depth3BlockPass *p = d->blocks;
    if (!depth3_blocks_any(d)) return;
    for (int run = 0; run < 2; run++) {
        const int list = run == 0 ? BLOCK3_LIST_MAIN_OPAQUE : BLOCK3_LIST_MAIN_CUTOUT;
        if (p->list_count[list] == 0) continue;
        bind(p, pass, p->lit[run]);
        depth3_bind_lit(d, pass, cmd, vu, fu);
        push_block(p, cmd);
        draw_list(p, pass, list, 0, p->list_count[list]);
    }
    if (p->wire && p->wire_pipeline != NULL) {   /* the edges of every quad, over the faces */
        bind(p, pass, p->wire_pipeline);
        SDL_PushGPUVertexUniformData(cmd, 0, vu, sizeof *vu);
        push_block(p, cmd);
        draw_list(p, pass, BLOCK3_LIST_MAIN_OPAQUE, 0, p->list_count[BLOCK3_LIST_MAIN_OPAQUE]);
        draw_list(p, pass, BLOCK3_LIST_MAIN_CUTOUT, 0, p->list_count[BLOCK3_LIST_MAIN_CUTOUT]);
    }
}

/* The opaque and cutout lists from 'opaque' into a shadow target through 'matrix'. */
static void draw_casters(struct Depth3BlockPass *p, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *matrix,
                         int opaque)
{
    for (int run = 0; run < 2; run++) {
        if (p->list_count[opaque + run] == 0) continue;
        bind(p, pass, p->shadow[run]);
        SDL_PushGPUVertexUniformData(cmd, 0, matrix, 16 * sizeof(float));
        push_block(p, cmd);   /* the origin's wrap: a leaf's holes in its shadow where they are in the leaf */
        draw_list(p, pass, opaque + run, 0, p->list_count[opaque + run]);
    }
}

void depth3_blocks_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *matrix, int cascade)
{
    if (!depth3_blocks_casts(d) || cascade < 0 || cascade > 1) return;
    draw_casters(d->blocks, pass, cmd, matrix, cascade == 0 ? BLOCK3_LIST_SUN0_OPAQUE : BLOCK3_LIST_SUN1_OPAQUE);
}

void depth3_blocks_draw_lamp_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *matrix)
{
    if (!depth3_blocks_casts(d)) return;
    draw_casters(d->blocks, pass, cmd, matrix, BLOCK3_LIST_LAMP_OPAQUE);
}

float depth3_blocks_clear_next(const Depth3 *d)
{
    const struct Depth3BlockPass *p = d->blocks;
    if (!depth3_blocks_clear_any(d) || p->clear_drawn >= p->list_count[BLOCK3_LIST_CLEAR]) return -1.0f;
    return p->clear_distance2[p->clear_drawn];
}

void depth3_blocks_draw_clear(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                              const Depth3FragmentUniforms *fu, float limit2, bool beyond)
{
    struct Depth3BlockPass *p = d->blocks;
    if (!depth3_blocks_clear_any(d)) return;
    const Uint32 from = p->clear_drawn, count = p->list_count[BLOCK3_LIST_CLEAR];
    Uint32 end = from;
    while (end < count && (beyond ? p->clear_distance2[end] > limit2 : p->clear_distance2[end] >= limit2)) end++;
    if (end == from) return;
    bind(p, pass, p->lit[BLOCK3_MESH_CLEAR]);
    depth3_bind_lit(d, pass, cmd, vu, fu);
    push_block(p, cmd);
    draw_list(p, pass, BLOCK3_LIST_CLEAR, from, end - from);
    p->clear_drawn = end;
}
