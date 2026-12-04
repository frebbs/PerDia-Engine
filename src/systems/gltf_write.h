/* =============================================================================
 * systems/gltf_write.h: writing a mesh to a glTF 2.0 binary file (.glb)
 *
 * glTF is the open format other programs read 3D models from (Blender, web
 * viewers, game engines). Its BINARY form, a .glb file, is one file of
 * three parts, every number little-endian:
 *     a 12-byte header        "glTF", the version 2, the whole file's length
 *     a JSON chunk            what the data is: one scene, one node, one mesh,
 *                             its primitives and, for each, where its numbers
 *                             are ("accessors" into "buffer views")
 *     a BIN chunk             the numbers themselves
 * Each chunk is its length, its kind and its bytes, padded to a multiple of
 * 4 (the JSON with spaces, the BIN with zeros), as the specification asks.
 *
 * WHAT IS WRITTEN: one mesh of 1 to GLTF_PRIMITIVES_MAX primitives, each a
 * list of triangles: per vertex a POSITION (3 floats; its accessor carries
 * the true min and max, which glTF requires), a NORMAL (3 floats, length
 * 1) and, if asked, COLOR_0 (4 unsigned bytes read as 0..1: a quarter of
 * the size of floats), INTERLEAVED (one vertex's attributes side by side,
 * 28 bytes, or 24 with no colour); then its vertex numbers as 32-bit
 * unsigned ints. In the BIN chunk: primitive 0's vertices, its numbers,
 * primitive 1's vertices, and so on.
 *
 * THE PATTERN: STREAMING. A planet of millions of vertices should not be
 * held twice (once by its generator, once as the file's bytes), so the
 * writer takes the data in pieces, in the file's order, and writes each
 * piece at once through a 64 KB buffer of its own:
 *     gltf_begin     the counts, known up front (each primitive's vertices
 *                    and numbers): the file's layout follows from them
 *     gltf_vertices  any number of times, until the primitive has them all
 *     gltf_indices   any number of times, until the primitive has them all
 *                    (then the next primitive's vertices, and so on)
 *     gltf_end       the JSON, now that the min and max are known
 * The JSON comes FIRST in the file but is known LAST, so gltf_begin leaves
 * room for it: the longest the JSON can be with these counts (every min
 * and max written at its widest), and gltf_end writes it there, padded
 * with spaces (which JSON allows). So the room depends on the counts only,
 * never on the data. Chosen over one call with whole arrays, which would
 * need the planet whole in memory (about 4 GB at level 6).
 *
 * WRITTEN SAFELY, as systems/kvfile.c writes: to "<path>.tmp", renamed over
 * <path> by gltf_end only when everything went well. A failure (a full
 * disk, data out of order, a number past the vertex count) leaves the old
 * file as it was and removes the temporary one.
 *
 * DETERMINISTIC: the same calls give the same bytes, on every machine (no
 * time, no path, nothing but the data and the generator string in the file).
 *
 * Ownership: the GltfWriter is the caller's (about 82 KB: a static, or on
 * the heap, not the stack of a worker thread) and OWNS its open file until
 * gltf_end or gltf_abandon. The data handed in is only read, during the call.
 * One thread uses a writer. Depends on SDL alone: no game, no GPU.
 *
 * Example (from gen/gen_planet.c):
 *     GltfDesc d = { .generator = GEN_GENERATOR, .color = color, .primitives = 1 };
 *     ...
 *     d.vertices[0] = vertices > SDL_MAX_UINT32 ? 0 : (Uint32)vertices;   // 0: refused by gltf_file_size
 *     d.indices[0] = indices > SDL_MAX_UINT32 ? 0 : (Uint32)indices;
 *     ...
 *     ok = ok && gltf_begin(w, o->out, &gd);
 *     ...
 *     return gltf_vertices(w, verts, PLANET3_GRID_VERTICES);   // one patch's, again and again
 *     ...
 *     if (!gltf_indices(w, numbers, PLANET3_GRID_INDICES)) return false;
 *     ...
 *     ok = ok && gltf_end(w);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>

/* The most primitives a mesh may have; the room for the JSON, for the file
 * names (with ".tmp" added) and for the generator string ('\0' included);
 * the size of the writer's buffer. */
enum {
    GLTF_PRIMITIVES_MAX = 16,
    GLTF_JSON_MAX = 16384,
    GLTF_PATH_MAX = 1024,
    GLTF_GENERATOR_MAX = 96,
    GLTF_BUFFER_SIZE = 65536,
};

/* One vertex as the caller hands it in. 'color' is 0..1 (red, green, blue,
 * alpha), stored as bytes (rounded; outside 0..1 clamped); ignored with no
 * colour. 'normal' should be length 1. */
typedef struct GltfVertex {
    float position[3];
    float normal[3];
    float color[4];
} GltfVertex;

/* What the file will hold (a value, copied by gltf_begin). Each primitive
 * has at least 1 vertex and at least 3 numbers, a multiple of 3 (triangles). */
typedef struct GltfDesc {
    const char *generator;                       /* BORROWED during gltf_begin: asset.generator (cut to fit;
                                                  * a '"', '\\' or control character becomes '?') */
    bool        color;                           /* write COLOR_0 */
    int         primitives;                      /* 1 to GLTF_PRIMITIVES_MAX */
    Uint32      vertices[GLTF_PRIMITIVES_MAX];   /* each primitive's vertex count */
    Uint32      indices[GLTF_PRIMITIVES_MAX];    /* each primitive's vertex numbers (3 a triangle) */
} GltfDesc;

/* A file being written. The caller owns the struct; the fields are the
 * writer's own: read them, change nothing. Zeroed: not writing. */
typedef struct GltfWriter {
    SDL_IOStream *io;                          /* OWNED: the temporary file, open from begin to end */
    char          path[GLTF_PATH_MAX];         /* the file to make */
    char          tmp[GLTF_PATH_MAX];          /* "<path>.tmp", written first */
    char          generator[GLTF_GENERATOR_MAX];
    GltfDesc      desc;                        /* the counts (desc.generator is not kept: see 'generator') */
    Uint32        json_room;                   /* bytes kept for the JSON chunk's data (a multiple of 4) */
    Uint64        bin_length;                  /* the BIN chunk's data, bytes */
    int           prim;                        /* the primitive being written */
    Uint32        vertices_done, indices_done; /* of that primitive */
    float         min[GLTF_PRIMITIVES_MAX][3]; /* each primitive's POSITION bounds, so far */
    float         max[GLTF_PRIMITIVES_MAX][3];
    bool          failed;                      /* a call went wrong: gltf_end will refuse */
    size_t        used;                        /* bytes waiting in 'buffer' */
    Uint8         buffer[GLTF_BUFFER_SIZE];    /* bytes on their way to the file */
} GltfWriter;

/* The bytes a file with 'desc's counts will have (header, both chunks), or
 * 0 for counts gltf_begin refuses. Lets a caller say up front how big a
 * file is, or that it is too big: a .glb's length is a 32-bit number, so
 * no file may pass 4 GiB - 1 bytes. */
Uint64 gltf_file_size(const GltfDesc *desc);

/* Opens "<path>.tmp" and writes the header's and the JSON's room (zeros
 * for now). False (logged; 'w' zeroed, no file left): bad counts, a file
 * that would pass 4 GiB, a path too long, or the file cannot be made. */
bool gltf_begin(GltfWriter *w, const char *path, const GltfDesc *desc);

/* The next 'count' vertices of the current primitive. False (and the
 * writer failed) when that is more than it has left, when its vertices are
 * already all written, a position is not a finite number, or the disk
 * refuses. */
bool gltf_vertices(GltfWriter *w, const GltfVertex *v, Uint32 count);

/* The next 'count' vertex numbers of the current primitive, each counted
 * from ITS first vertex (0 to its vertex count - 1). Only after all its
 * vertices. False (and the writer failed) for a number out of range, more
 * numbers than it has left, numbers before its vertices, or a disk error. */
bool gltf_indices(GltfWriter *w, const Uint32 *indices, Uint32 count);

/* Writes the JSON (with the min and max) and the header, closes the file
 * and renames it over 'path'. False (logged; the temporary file removed,
 * any old 'path' left as it was) when a call failed or data is missing.
 * 'w' is zeroed either way. */
bool gltf_end(GltfWriter *w);

/* Gives up a file being written: closed, the temporary file removed, 'w'
 * zeroed. Safe on a zeroed writer. */
void gltf_abandon(GltfWriter *w);
