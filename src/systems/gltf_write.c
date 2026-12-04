/* =============================================================================
 * systems/gltf_write.c: a mesh to a glTF 2.0 binary file (see gltf_write.h)
 *
 * THE FILE'S LAYOUT, all of it decided by gltf_begin from the counts:
 *     0                     header: magic, version 2, total length (12 bytes)
 *     12                    JSON chunk: its length, "JSON", then json_room bytes
 *     20 + json_room        BIN chunk: its length, "BIN\0", then the data:
 *                           for each primitive, its vertices (stride 28 or
 *                           24 bytes), then its numbers (4 bytes each)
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
 * THE JSON is printed with snprintf into a buffer on the writer. Its
 * floats (the min and max) with "%.9g": nine significant digits, enough to
 * give back exactly the same float when read (any float needs at most
 * nine), and at most 15 characters ("-3.40282347e+38"), which is how the
 * room is worked out: the JSON printed once with every min and max at
 * -FLT_MAX, its widest.
 * ============================================================================= */

#include "systems/gltf_write.h"

#include <float.h>   /* FLT_MAX */
#include <stdarg.h>  /* va_list */
#include <stdio.h>   /* vsnprintf, snprintf: "%.9g" as the C library prints it */
#include <SDL3/SDL.h>

enum {
    HEADER = 12,                 /* magic, version, length */
    CHUNK_HEAD = 8,              /* a chunk's length and kind */
    MAGIC = 0x46546C67,          /* "glTF" read as a little-endian number */
    KIND_JSON = 0x4E4F534A,      /* "JSON" */
    KIND_BIN = 0x004E4942,       /* "BIN\0" */
    FLOAT = 5126, UBYTE = 5121, UINT = 5125,   /* glTF's componentType numbers (OpenGL's) */
    ARRAY_BUFFER = 34962, ELEMENT_ARRAY_BUFFER = 34963,
    TRIANGLES = 4,
};

/* Bytes one vertex takes in the file: position and normal, then the colour if any. */
static Uint32 stride_of(const GltfDesc *d)
{
    return d->color ? 28u : 24u;
}

static bool counts_ok(const GltfDesc *d)
{
    if (d == NULL || d->primitives < 1 || d->primitives > GLTF_PRIMITIVES_MAX) return false;
    for (int p = 0; p < d->primitives; p++) {
        if (d->vertices[p] < 1 || d->indices[p] < 3 || d->indices[p] % 3 != 0) return false;
    }
    return true;
}

/* The BIN chunk's data: every primitive's vertices and numbers. */
static Uint64 bin_length_of(const GltfDesc *d)
{
    Uint64 n = 0;
    for (int p = 0; p < d->primitives; p++) n += (Uint64)d->vertices[p] * stride_of(d) + (Uint64)d->indices[p] * 4u;
    return n;
}

/* ---- The JSON ---------------------------------------------------------------------- */

/* Text appended to a fixed buffer; 'over' once it did not fit. */
typedef struct Json {
    char  *text;   /* BORROWED: the writer's buffer */
    size_t size, used;
    bool   over;
} Json;

static void put(Json *j, SDL_PRINTF_FORMAT_STRING const char *fmt, ...) SDL_PRINTF_VARARG_FUNC(2);
static void put(Json *j, const char *fmt, ...)
{
    if (j->over) return;
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(j->text + j->used, j->size - j->used, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= j->size - j->used) {
        j->over = true;
        return;
    }
    j->used += (size_t)n;
}

/* The three numbers of a min or max, as a JSON array. */
static void put_vec3(Json *j, const char *name, const float v[3])
{
    put(j, ",\"%s\":[%.9g,%.9g,%.9g]", name, (double)v[0], (double)v[1], (double)v[2]);
}

/* The buffer views and accessors of primitive 'p', whose block starts at
 * 'offset' in the BIN chunk. Views: 2p (vertices), 2p + 1 (numbers);
 * the accessors are numbered in make_json. */
static void put_views(Json *j, const GltfWriter *w, int p, Uint64 offset, bool first)
{
    const Uint64 vbytes = (Uint64)w->desc.vertices[p] * stride_of(&w->desc);
    put(j, "%s{\"buffer\":0,\"byteOffset\":%llu,\"byteLength\":%llu,\"byteStride\":%u,\"target\":%d}", first ? "" : ",",
        (unsigned long long)offset, (unsigned long long)vbytes, (unsigned)stride_of(&w->desc), ARRAY_BUFFER);
    put(j, ",{\"buffer\":0,\"byteOffset\":%llu,\"byteLength\":%llu,\"target\":%d}", (unsigned long long)offset + (unsigned long long)vbytes,
        (unsigned long long)w->desc.indices[p] * 4ull, ELEMENT_ARRAY_BUFFER);
}

/* Primitive 'p's accessors, in the order make_json numbers them: position,
 * normal, colour (if any), its vertex numbers. */
static void put_accessors(Json *j, const GltfWriter *w, int p, bool worst, bool first)
{
    static const float WIDEST[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
    const unsigned n = (unsigned)w->desc.vertices[p];
    put(j, "%s{\"bufferView\":%d,\"byteOffset\":0,\"componentType\":%d,\"count\":%u,\"type\":\"VEC3\"", first ? "" : ",",
        2 * p, FLOAT, n);
    put_vec3(j, "min", worst ? WIDEST : w->min[p]);
    put_vec3(j, "max", worst ? WIDEST : w->max[p]);
    put(j, "},{\"bufferView\":%d,\"byteOffset\":12,\"componentType\":%d,\"count\":%u,\"type\":\"VEC3\"}", 2 * p, FLOAT, n);
    if (w->desc.color) {
        put(j, ",{\"bufferView\":%d,\"byteOffset\":24,\"componentType\":%d,\"normalized\":true,\"count\":%u,\"type\":\"VEC4\"}",
            2 * p, UBYTE, n);
    }
    put(j, ",{\"bufferView\":%d,\"byteOffset\":0,\"componentType\":%d,\"count\":%u,\"type\":\"SCALAR\"}", 2 * p + 1, UINT,
        (unsigned)w->desc.indices[p]);
}

/* The whole JSON into 'out' ('worst': every min and max at its widest,
 * for the room). Its length, or 0 if it did not fit. */
static size_t make_json(const GltfWriter *w, bool worst, char *out, size_t size)
{
    Json j = { out, size, 0, false };
    const int per = w->desc.color ? 4 : 3;   /* accessors a primitive */
    put(&j, "{\"asset\":{\"version\":\"2.0\",\"generator\":\"%s\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
            "\"nodes\":[{\"mesh\":0}],\"meshes\":[{\"primitives\":[", w->generator);
    for (int p = 0; p < w->desc.primitives; p++) {
        const int a = p * per;
        put(&j, "%s{\"attributes\":{\"POSITION\":%d,\"NORMAL\":%d", p == 0 ? "" : ",", a, a + 1);
        if (w->desc.color) put(&j, ",\"COLOR_0\":%d", a + 2);
        put(&j, "},\"indices\":%d,\"mode\":%d}", a + per - 1, TRIANGLES);
    }
    put(&j, "]}],\"buffers\":[{\"byteLength\":%llu}],\"bufferViews\":[", (unsigned long long)w->bin_length);
    Uint64 offset = 0;
    for (int p = 0; p < w->desc.primitives; p++) {
        put_views(&j, w, p, offset, p == 0);
        offset += (Uint64)w->desc.vertices[p] * stride_of(&w->desc) + (Uint64)w->desc.indices[p] * 4u;
    }
    put(&j, "],\"accessors\":[");
    for (int p = 0; p < w->desc.primitives; p++) put_accessors(&j, w, p, worst, p == 0);
    put(&j, "]}");
    return j.over ? 0 : j.used;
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
    const size_t n = json != NULL ? make_json(w, true, json, GLTF_JSON_MAX) : 0;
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
        grow_bounds(w, x->position);
        if (!room(w, 28)) return false;
        for (int k = 0; k < 3; k++) put_f32(w, x->position[k]);
        for (int k = 0; k < 3; k++) put_f32(w, x->normal[k]);
        if (w->desc.color) {
            Uint8 *b = w->buffer + w->used;
            for (int k = 0; k < 4; k++) b[k] = color_byte(x->color[k]);
            w->used += 4;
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
    const size_t n = json != NULL ? make_json(w, false, json, GLTF_JSON_MAX) : 0;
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

bool gltf_end(GltfWriter *w)
{
    if (w->io == NULL) return false;
    if (!w->failed && w->prim != w->desc.primitives) (void)refuse(w, "data missing: fewer vertices or numbers than given to gltf_begin");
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
