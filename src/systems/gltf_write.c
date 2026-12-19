/* =============================================================================
 * systems/gltf_write.c: a mesh to a glTF 2.0 binary file (see gltf_write.h)
 *
 * THE FILE'S LAYOUT, all of it decided by gltf_begin from the counts:
 *     0                     header: magic, version 2, total length (12 bytes)
 *     12                    JSON chunk: its length, "JSON", then json_room bytes
 *     20 + json_room        BIN chunk: its length, "BIN\0", then the data:
 *                           for each primitive, its vertices (24 to 72
 *                           bytes each), then its numbers (4 bytes each);
 *                           then, written by gltf_end, the inverse bind
 *                           matrices, each channel's times and values, the
 *                           targets' deltas and the pictures
 *                           (gltf_write_json.c numbers them)
 * Every block's length is a multiple of 4 (the stride and the numbers are),
 * so every block starts on a multiple of 4, as glTF wants for floats and
 * 32-bit ints. The data is written front to back as it comes in; only the
 * first 20 + json_room bytes are written twice (zeros at the start, the
 * real header and JSON at the end, after a seek back to 0).
 *
 * LITTLE-ENDIAN on any machine: every number goes into the buffer byte by
 * byte, lowest first (put_u32), never as a copy of memory, so a big-endian
 * machine writes the same file. A float goes through its bit pattern
 * (SDL_memcpy into a Uint32: the one portable way to read a float's bits).
 *
 * THE JSON is printed by systems/gltf_write_json.c with snprintf into a
 * buffer of its own. Its floats with "%.9g": nine significant digits,
 * enough to give back exactly the same float when read (any float needs at
 * most nine), and at most 15 characters ("-3.40282347e+38"), which is how
 * the room is worked out: the JSON printed once with every min and max at
 * -FLT_MAX, its widest.
 * ============================================================================= */

#include "systems/gltf_write_internal.h"

#include <float.h>   /* FLT_MAX */
#include <SDL3/SDL.h>

enum {
    HEADER = 12,                 /* magic, version, length */
    CHUNK_HEAD = 8,              /* a chunk's length and kind */
    MAGIC = 0x46546C67,          /* "glTF" read as a little-endian number */
    KIND_JSON = 0x4E4F534A,      /* "JSON" */
    KIND_BIN = 0x004E4942,       /* "BIN\0" */
};

/* A channel's keys and values are whole and usable: a joint's needs the
 * skin and a joint of it, the weights' need targets. */
static bool channel_ok(const GltfDesc *d, const GltfChannel *c)
{
    if (c->clip < 0 || c->clip >= d->clips || (int)c->target < 0 || c->target > GLTF_TARGET_WEIGHTS) return false;
    if (c->target == GLTF_TARGET_WEIGHTS ? d->targets < 1 : (!d->skin || c->joint < 0 || c->joint >= d->joints)) return false;
    if ((int)c->interpolation < 0 || c->interpolation > GLTF_INTERP_CUBIC) return false;
    if (c->times == NULL || c->values == NULL) return false;
    if (c->keys < (c->interpolation == GLTF_INTERP_CUBIC ? 2u : 1u) || c->keys > 0x1000000u) return false;
    for (Uint32 k = 0; k < c->keys; k++) {   /* finite, and rising (glTF asks for strictly rising times) */
        if (SDL_isinff(c->times[k]) || SDL_isnanf(c->times[k]) || (k > 0 && c->times[k] <= c->times[k - 1])) return false;
    }
    return true;
}

/* Every target delta of 'd' is a finite number (NULL: zeros). */
static bool deltas_ok(const GltfDesc *d)
{
    if (d->targets < 0 || d->targets > GLTF_TARGETS_MAX) return false;
    for (int p = 0; p < d->primitives; p++) {
        for (int t = 0; t < d->targets; t++) {
            const float *v = d->target_delta[p][t];
            for (Uint32 i = 0; v != NULL && i < d->vertices[p] * (Uint32)GLTF_TARGET_FLOATS; i++) {
                if (SDL_isinff(v[i]) || SDL_isnanf(v[i])) return false;
            }
        }
    }
    return true;
}

/* The materials of 'd' hang together: each picture a material reads is
 * there (and the vertices have u, v to read it by), each picture is read
 * and has bytes, every number is finite. */
static bool materials_ok(const GltfDesc *d)
{
    if (d->pictures < 0 || d->pictures > GLTF_PICTURES_MAX) return false;
    bool read[GLTF_PICTURES_MAX] = { false };
    for (int p = 0; d->materials && p < d->primitives; p++) {
        const GltfMaterial *m = &d->material[p];
        const float numbers[] = { m->base_color[0], m->base_color[1], m->base_color[2], m->base_color[3], m->metallic,
                                  m->roughness, m->emissive[0], m->emissive[1], m->emissive[2], m->emissive_strength,
                                  m->normal_scale, m->occlusion_strength, m->alpha_cutoff };
        for (size_t k = 0; k < SDL_arraysize(numbers); k++) {
            if (SDL_isinff(numbers[k]) || SDL_isnanf(numbers[k])) return false;
        }
        if ((int)m->alpha < 0 || m->alpha > GLTF_ALPHA_BLEND || m->emissive_strength < 0.0f) return false;
        for (int s = 0; s < GLTF_SLOTS; s++) {
            if (m->picture[s] == 0) continue;
            if (m->picture[s] > d->pictures || !d->uv) return false;
            read[m->picture[s] - 1] = true;
        }
    }
    for (int i = 0; i < d->pictures; i++) {
        const GltfPicture *pic = &d->picture[i];
        if (!read[i] || pic->png == NULL || pic->bytes == 0) return false;   /* glTF: no image left unused */
        if ((int)pic->wrap_u < 0 || pic->wrap_u > GLTF_WRAP_MIRROR || (int)pic->wrap_v < 0 || pic->wrap_v > GLTF_WRAP_MIRROR) {
            return false;
        }
    }
    return true;
}

/* The extras of 'd' hang together: joints with parents before them, each
 * clip with a channel, the materials' pictures (materials_ok), finite deltas. */
static bool extras_ok(const GltfDesc *d)
{
    if (d->joints < 0 || d->joints > GLTF_JOINTS_MAX || (d->skin && d->joints < 1)) return false;
    if (!d->skin && d->joints != 0) return false;   /* joints need the skin (and so do their channels: channel_ok) */
    if (!deltas_ok(d)) return false;
    for (int k = 0; k < d->joints; k++) {
        if (d->joint[k].parent < -1 || d->joint[k].parent >= k) return false;
    }
    if (d->clips < 0 || d->clips > GLTF_CLIPS_MAX || d->channels < 0 || d->channels > GLTF_CHANNELS_MAX) return false;
    for (int c = 0; c < d->channels; c++) {
        if (!channel_ok(d, &d->channel[c])) return false;
    }
    for (int k = 0; k < d->clips; k++) {
        bool used = false;
        for (int c = 0; c < d->channels; c++) used = used || d->channel[c].clip == k;
        if (!used) return false;   /* glTF: an animation has at least one channel */
    }
    return materials_ok(d) && (d->materials || d->pictures == 0);
}

static bool counts_ok(const GltfDesc *d)
{
    if (d == NULL || d->primitives < 1 || d->primitives > GLTF_PRIMITIVES_MAX) return false;
    for (int p = 0; p < d->primitives; p++) {
        if (d->vertices[p] < 1 || d->indices[p] < 3 || d->indices[p] % 3 != 0) return false;
    }
    return extras_ok(d);
}

/* The BIN chunk's data: every primitive's vertices and numbers, then the extras. */
static Uint64 bin_length_of(const GltfDesc *d)
{
    return gltf_primitives_length(d) + gltf_tail_length(d);
}

/* ---- Bytes to the file -------------------------------------------------------------- */

static bool flush(GltfWriter *w)
{
    if (w->used > 0 && SDL_WriteIO(w->io, w->buffer, w->used) != w->used) {
        SDL_Log("glTF: write failed (%s): %s", w->tmp, SDL_GetError());
        w->failed = true;
    }
    w->used = 0;
    return !w->failed;
}

/* Room for 'n' more bytes in the buffer (flushing it first if need be). */
static bool room(GltfWriter *w, size_t n)
{
    return w->used + n <= sizeof w->buffer || flush(w);
}

static void put_u32(GltfWriter *w, Uint32 v)
{
    Uint8 *b = w->buffer + w->used;
    b[0] = (Uint8)(v & 0xFFu); b[1] = (Uint8)((v >> 8) & 0xFFu); b[2] = (Uint8)((v >> 16) & 0xFFu); b[3] = (Uint8)(v >> 24);
    w->used += 4;
}

static void put_f32(GltfWriter *w, float f)
{
    Uint32 bits;
    SDL_memcpy(&bits, &f, sizeof bits);   /* the float's bits as they are */
    put_u32(w, bits);
}

static Uint8 color_byte(float c)
{
    return (Uint8)(SDL_clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f);
}

/* ---- The calls -------------------------------------------------------------------------- */

/* The generator string, kept on the writer, made safe inside JSON quotes. */
static void keep_generator(GltfWriter *w, const char *g)
{
    size_t n = 0;
    for (; g != NULL && g[n] != '\0' && n + 1 < sizeof w->generator; n++) {
        const char c = g[n];
        w->generator[n] = (c == '"' || c == '\\' || (unsigned char)c < 0x20u || c == 0x7F) ? '?' : c;
    }
    w->generator[n] = '\0';
}

Uint64 gltf_file_size(const GltfDesc *desc)
{
    if (!counts_ok(desc)) return 0;
    GltfWriter *w = SDL_calloc(1, sizeof *w);   /* the JSON's room needs a writer's fields; too big for the stack */
    if (w == NULL) return 0;
    w->desc = *desc;
    keep_generator(w, desc->generator);   /* its length is part of the JSON's */
    w->bin_length = bin_length_of(desc);
    char *json = SDL_malloc(GLTF_JSON_MAX);
    const size_t n = json != NULL ? gltf_make_json(w, true, json, GLTF_JSON_MAX) : 0;
    const Uint64 size = n == 0 ? 0 : HEADER + CHUNK_HEAD + ((n + 3u) & ~(Uint64)3) + CHUNK_HEAD + w->bin_length;
    SDL_free(json);
    SDL_free(w);
    return size > 0xFFFFFFFFu ? 0 : size;
}

bool gltf_begin(GltfWriter *w, const char *path, const GltfDesc *desc)
{
    SDL_memset(w, 0, sizeof *w);
    const Uint64 size = gltf_file_size(desc);
    const int n = SDL_snprintf(w->tmp, sizeof w->tmp, "%s.tmp", path != NULL ? path : "");
    if (size == 0 || path == NULL || n <= 0 || (size_t)n >= sizeof w->tmp) {
        SDL_Log("glTF: refused (bad counts, a file past 4 GiB, or a path too long)");
        SDL_memset(w, 0, sizeof *w);
        return false;
    }
    SDL_strlcpy(w->path, path, sizeof w->path);
    w->desc = *desc;
    w->desc.generator = NULL;   /* not kept: borrowed only during this call */
    keep_generator(w, desc->generator);
    w->bin_length = bin_length_of(desc);
    w->json_room = (Uint32)(size - HEADER - 2 * CHUNK_HEAD - w->bin_length);
    for (int p = 0; p < GLTF_PRIMITIVES_MAX; p++) {
        for (int k = 0; k < 3; k++) { w->min[p][k] = FLT_MAX; w->max[p][k] = -FLT_MAX; }
    }
    w->io = SDL_IOFromFile(w->tmp, "wb");
    if (w->io == NULL) {
        SDL_Log("glTF: cannot make %s: %s", w->tmp, SDL_GetError());
        SDL_memset(w, 0, sizeof *w);
        return false;
    }
    /* Zeros where the header and the JSON will go, then the BIN chunk's head. */
    for (Uint32 at = 0; at < HEADER + CHUNK_HEAD + w->json_room; at += 4) {
        if (room(w, 4)) put_u32(w, 0);
    }
    if (room(w, CHUNK_HEAD)) {
        put_u32(w, (Uint32)w->bin_length);
        put_u32(w, KIND_BIN);
    }
    if (w->failed) {
        gltf_abandon(w);
        return false;
    }
    return true;
}

/* Marks the writer failed with a reason; false, for a return. */
static bool refuse(GltfWriter *w, const char *why)
{
    if (!w->failed) SDL_Log("glTF: %s", why);
    w->failed = true;
    return false;
}

static void grow_bounds(GltfWriter *w, const float p[3])
{
    for (int k = 0; k < 3; k++) {
        if (p[k] < w->min[w->prim][k]) w->min[w->prim][k] = p[k];
        if (p[k] > w->max[w->prim][k]) w->max[w->prim][k] = p[k];
    }
}

bool gltf_vertices(GltfWriter *w, const GltfVertex *v, Uint32 count)
{
    if (w->io == NULL || w->failed) return false;
    if (w->prim >= w->desc.primitives || count > w->desc.vertices[w->prim] - w->vertices_done) {
        return refuse(w, "more vertices than the primitive has");
    }
    for (Uint32 i = 0; i < count; i++) {
        const GltfVertex *x = &v[i];
        for (int k = 0; k < 3; k++) {
            if (!SDL_isinff(x->position[k]) && !SDL_isnanf(x->position[k])) continue;
            return refuse(w, "a position that is not a finite number");
        }
        for (int k = 0; w->desc.skin && k < 4; k++) {
            if (x->joints[k] >= w->desc.joints) return refuse(w, "a vertex's joint past the skin's joints");
        }
        grow_bounds(w, x->position);
        if (!room(w, 72)) return false;   /* the longest vertex */
        for (int k = 0; k < 3; k++) put_f32(w, x->position[k]);
        for (int k = 0; k < 3; k++) put_f32(w, x->normal[k]);
        if (w->desc.color) {
            Uint8 *b = w->buffer + w->used;
            for (int k = 0; k < 4; k++) b[k] = color_byte(x->color[k]);
            w->used += 4;
        }
        if (w->desc.uv) {
            put_f32(w, x->uv[0]);
            put_f32(w, x->uv[1]);
        }
        if (w->desc.skin) {
            SDL_memcpy(w->buffer + w->used, x->joints, 4);   /* four bytes, as they are */
            w->used += 4;
            for (int k = 0; k < 4; k++) put_f32(w, x->weights[k]);
        }
        if (w->desc.tangent) {   /* last: gltf_layout puts it after the rest */
            for (int k = 0; k < 4; k++) put_f32(w, x->tangent[k]);
        }
    }
    w->vertices_done += count;
    return true;
}

bool gltf_indices(GltfWriter *w, const Uint32 *indices, Uint32 count)
{
    if (w->io == NULL || w->failed) return false;
    if (w->prim >= w->desc.primitives || w->vertices_done < w->desc.vertices[w->prim]) {
        return refuse(w, "vertex numbers before the primitive's vertices");
    }
    if (count > w->desc.indices[w->prim] - w->indices_done) return refuse(w, "more vertex numbers than the primitive has");
    const Uint32 n = w->desc.vertices[w->prim];
    for (Uint32 i = 0; i < count; i++) {
        if (indices[i] >= n) return refuse(w, "a vertex number past the primitive's vertices");
        if (!room(w, 4)) return false;
        put_u32(w, indices[i]);
    }
    w->indices_done += count;
    if (w->indices_done == w->desc.indices[w->prim]) {   /* the primitive is whole: on to the next */
        w->prim++;
        w->vertices_done = w->indices_done = 0;
    }
    return true;
}

/* The header and the JSON chunk, into the buffer (empty: just flushed). */
static bool put_head(GltfWriter *w)
{
    char *json = SDL_malloc(GLTF_JSON_MAX);
    const size_t n = json != NULL ? gltf_make_json(w, false, json, GLTF_JSON_MAX) : 0;
    if (n == 0 || n > w->json_room || HEADER + CHUNK_HEAD + (size_t)w->json_room > sizeof w->buffer) {
        SDL_free(json);
        return refuse(w, "the JSON did not fit its room");
    }
    put_u32(w, MAGIC);
    put_u32(w, 2);
    put_u32(w, (Uint32)(HEADER + 2 * CHUNK_HEAD + w->json_room + w->bin_length));
    put_u32(w, w->json_room);
    put_u32(w, KIND_JSON);
    SDL_memcpy(w->buffer + w->used, json, n);
    SDL_memset(w->buffer + w->used + n, ' ', w->json_room - n);   /* JSON's padding: spaces */
    w->used += w->json_room;
    SDL_free(json);
    return true;
}

/* 'n' floats, little-endian, through the buffer. */
static void put_floats(GltfWriter *w, const float *v, Uint32 n)
{
    for (Uint32 i = 0; i < n && room(w, 4); i++) put_f32(w, v[i]);
}

/* The blocks after the last primitive (gltf_write_json.c numbers them):
 * the inverse bind matrices, each channel's times and values, the targets'
 * deltas, the pictures and their padding. */
static void put_tail(GltfWriter *w)
{
    const GltfDesc *d = &w->desc;
    for (int k = 0; d->skin && k < d->joints; k++) put_floats(w, d->joint[k].inverse_bind, 16);
    for (int c = 0; c < d->channels; c++) {
        const GltfChannel *ch = &d->channel[c];
        put_floats(w, ch->times, ch->keys);
        put_floats(w, ch->values, ch->keys * gltf_channel_floats(d, ch));
    }
    for (int p = 0; p < d->primitives; p++) {
        for (int t = 0; t < d->targets; t++) {
            const float *v = d->target_delta[p][t];
            const Uint32 n = d->vertices[p] * (Uint32)GLTF_TARGET_FLOATS;
            if (v != NULL) put_floats(w, v, n);
            for (Uint32 i = 0; v == NULL && i < n && room(w, 4); i++) put_u32(w, 0);   /* no deltas: zeros */
        }
    }
    for (int k = 0; k < d->pictures; k++) {
        const GltfPicture *pic = &d->picture[k];
        for (Uint32 i = 0; i < pic->bytes; i++) {
            if (!room(w, 1)) return;
            w->buffer[w->used++] = pic->png[i];
        }
        for (Uint32 i = pic->bytes; i % 4u != 0u; i++) {   /* zeros to a multiple of 4 */
            if (!room(w, 1)) return;
            w->buffer[w->used++] = 0;
        }
    }
}

bool gltf_end(GltfWriter *w)
{
    if (w->io == NULL) return false;
    if (!w->failed && w->prim != w->desc.primitives) (void)refuse(w, "data missing: fewer vertices or numbers than given to gltf_begin");
    if (!w->failed) put_tail(w);
    if (!w->failed) (void)flush(w);
    if (!w->failed && SDL_SeekIO(w->io, 0, SDL_IO_SEEK_SET) < 0) (void)refuse(w, "cannot seek back to the start");
    if (!w->failed && put_head(w)) (void)flush(w);
    if (w->failed) {
        gltf_abandon(w);
        return false;
    }
    const bool closed = SDL_CloseIO(w->io);
    w->io = NULL;
    if (!closed || !SDL_RenamePath(w->tmp, w->path)) {
        SDL_Log("glTF: cannot finish %s: %s", w->path, SDL_GetError());
        (void)SDL_RemovePath(w->tmp);
        SDL_memset(w, 0, sizeof *w);
        return false;
    }
    SDL_memset(w, 0, sizeof *w);
    return true;
}

void gltf_abandon(GltfWriter *w)
{
    if (w->io != NULL) {
        (void)SDL_CloseIO(w->io);
        (void)SDL_RemovePath(w->tmp);
    }
    SDL_memset(w, 0, sizeof *w);
}
