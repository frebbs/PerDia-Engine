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
 * the size of floats), TEXCOORD_0 (2 floats: u, v) and the skin's JOINTS_0
 * (4 unsigned bytes) and WEIGHTS_0 (4 floats), INTERLEAVED (one vertex's
 * attributes side by side, 24 to 72 bytes, every one starting on a
 * multiple of 4 as glTF asks); then its vertex numbers as 32-bit unsigned
 * ints. In the BIN chunk: primitive 0's vertices, its numbers, primitive
 * 1's vertices, and so on.
 *
 * AND, IF ASKED (all of it off by default: a file without them is the
 * same bytes as before they were added):
 *   - TANGENTS ('tangent'): TANGENT, 4 floats a vertex after the rest (the
 *     way u grows, length 1, and w +1 or -1: glTF's handedness, the
 *     bitangent being cross(normal, tangent) times w);
 *   - MATERIALS: primitive p gets material p ('material[p]'): glTF's
 *     metallic-roughness model, its base colour, metallic and roughness
 *     factors, its emissive factor (and, past 1, the emissive strength
 *     extension, KHR_materials_emissive_strength), its alpha mode (with the
 *     cutoff of a mask), double-sided or not, and up to five pictures, one
 *     in each of glTF's slots (base colour, metallic-roughness, normal with
 *     its scale, occlusion with its strength, emissive), each one of the
 *     file's PICTURES ('picture': a PNG's bytes and how it repeats past its
 *     edges), any picture read by any number of materials;
 *   - a SKIN: 'joints' joints, each a node of its own (its parent, its rest
 *     translation, rotation and scale, its inverse bind matrix), the mesh's
 *     node skinned by them;
 *   - ANIMATIONS: 'clips' named clips of 'channels' channels, each moving
 *     one joint's translation, rotation or scale, or the mesh's morph
 *     target weights, through 'keys' keys (linear, step or cubic spline,
 *     as glTF defines them);
 *   - MORPH TARGETS: 'targets' shapes every primitive can be pushed
 *     towards (a blink, an open mouth, a swelling), each a POSITION and a
 *     NORMAL delta a vertex ('target_delta': six floats a vertex, BORROWED
 *     until gltf_end; NULL: all zero), the mesh's default weights and the
 *     targets' names (the mesh's extras.targetNames, as Blender writes them).
 * These are small and are written after the last primitive's numbers, at
 * gltf_end: the inverse bind matrices, each channel's times and values,
 * the targets' deltas (one block of 24 bytes a vertex for each primitive's
 * target), the picture (padded with zeros to a multiple of 4). Their counts and
 * every number that goes into the JSON (names, rest transforms, colours)
 * are known at gltf_begin, so the JSON's room is still worked out from the
 * description alone; the times' min and max and the targets' POSITION min
 * and max (which glTF requires) are printed at their widest for the room,
 * as positions' are.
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
 * Ownership: the GltfWriter is the caller's (about 90 KB: a static, or on
 * the heap, not the stack of a worker thread) and OWNS its open file until
 * gltf_end or gltf_abandon. The data handed in is only read, during the
 * call, except the description's pictures' 'png' bytes, each channel's
 * 'times' and 'values' and the 'target_delta' arrays: BORROWED from
 * gltf_begin until gltf_end, which writes them.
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
    GLTF_PRIMITIVES_MAX = 24,
    GLTF_JSON_MAX = 49152,
    GLTF_PATH_MAX = 1024,
    GLTF_GENERATOR_MAX = 96,
    GLTF_BUFFER_SIZE = 65536,
};

/* The most joints a skin, channels and clips a file may have, and the room
 * for a joint's or a clip's name ('\0' included). Small on purpose: the
 * writer is for test models, tools and generated rigs, not for a whole
 * film's animation. */
enum {
    GLTF_JOINTS_MAX = 32,
    GLTF_CHANNELS_MAX = 32,
    GLTF_CLIPS_MAX = 8,
    GLTF_NAME_MAX = 32,
    GLTF_TARGETS_MAX = 8,      /* morph targets a mesh */
    GLTF_TARGET_FLOATS = 6,    /* a vertex's delta: position x, y, z, then normal x, y, z */
    GLTF_PICTURES_MAX = 8,     /* pictures a file */
};

/* A material's five picture SLOTS, glTF's: base colour (RGBA: sRGB colour
 * and coverage), metallic-roughness (G roughness, B metalness), normal (RGB:
 * the normal in the surface's frame, x along the tangent, y along the
 * bitangent, z out), occlusion (R), emissive (RGB). The reader's names too. */
typedef enum GltfSlot {
    GLTF_SLOT_BASE,
    GLTF_SLOT_METAL_ROUGH,
    GLTF_SLOT_NORMAL,
    GLTF_SLOT_OCCLUSION,
    GLTF_SLOT_EMISSIVE,
    GLTF_SLOTS,
} GltfSlot;

/* glTF's alpha modes: the coverage ignored, cut at a cutoff, or blended. */
typedef enum GltfAlpha {
    GLTF_ALPHA_OPAQUE,
    GLTF_ALPHA_MASK,
    GLTF_ALPHA_BLEND,
} GltfAlpha;

/* How a picture repeats past its edges (glTF's sampler wrap: REPEAT is its
 * default and the zero here). */
typedef enum GltfWrap {
    GLTF_WRAP_REPEAT,
    GLTF_WRAP_CLAMP,
    GLTF_WRAP_MIRROR,
} GltfWrap;

/* One material as written. Zeroed it is a black, smooth dielectric with no
 * picture: set what is wanted (the samples set roughness 1). 'picture[slot]'
 * is 0 for none, or k for the description's picture k - 1 (so a zeroed
 * material reads none). Scales of 0 are written as 0: glTF's own default
 * for 'normal_scale' and 'occlusion_strength' is 1. */
typedef struct GltfMaterial {
    float     base_color[4];        /* 0..1 r, g, b, a (clamped to 0..1, as glTF asks) */
    float     metallic;             /* 0..1 */
    float     roughness;            /* 0..1 */
    float     emissive[3];          /* 0..1 r, g, b */
    float     emissive_strength;    /* the extension's multiplier, written when above 1 (0 or 1: not written) */
    float     normal_scale;         /* written with a normal picture */
    float     occlusion_strength;   /* written with an occlusion picture */
    GltfAlpha alpha;
    float     alpha_cutoff;         /* written with GLTF_ALPHA_MASK */
    bool      double_sided;
    Uint8     picture[GLTF_SLOTS];  /* 0: none; k: picture k - 1 */
} GltfMaterial;

/* One picture of the file: a PNG's bytes (BORROWED from gltf_begin until
 * gltf_end) and how it repeats along u and v. */
typedef struct GltfPicture {
    const Uint8 *png;
    Uint32       bytes;
    GltfWrap     wrap_u, wrap_v;
} GltfPicture;

/* What a channel moves, and how it goes between its keys (glTF's
 * "translation", "rotation", "scale"; "LINEAR", "STEP", "CUBICSPLINE"). */
typedef enum GltfTarget {
    GLTF_TARGET_TRANSLATION,   /* 3 numbers a key */
    GLTF_TARGET_ROTATION,      /* 4: a unit quaternion x, y, z, w */
    GLTF_TARGET_SCALE,         /* 3 */
    GLTF_TARGET_WEIGHTS,       /* the mesh's morph target weights: one a target, a key ("weights") */
} GltfTarget;

typedef enum GltfInterpolation {
    GLTF_INTERP_LINEAR,        /* straight between keys (a rotation: the shorter way round) */
    GLTF_INTERP_STEP,          /* each key held until the next */
    GLTF_INTERP_CUBIC,         /* a cubic spline: each key is an in-tangent, the value, an out-tangent */
} GltfInterpolation;

/* One joint of the skin: a node of its own. 'parent' is an EARLIER joint
 * (or -1: a root, in the scene itself). The rest pose is the node's
 * translation, rotation (a unit quaternion x, y, z, w) and scale; the
 * inverse bind matrix (column after column, as glTF stores it) takes a
 * point of the mesh as made into the joint's own space. */
typedef struct GltfJoint {
    char  name[GLTF_NAME_MAX];   /* written as the node's name (a '"', '\\' or control character becomes '?') */
    int   parent;
    float translation[3];
    float rotation[4];
    float scale[3];
    float inverse_bind[16];
} GltfJoint;

/* One channel of a clip: 'keys' times (seconds, rising) and their values
 * (keys x 3 or 4 numbers, or keys x the description's 'targets' for the
 * weights; three times as many for a cubic spline: in-tangent, value,
 * out-tangent for each key). 'times' and 'values' are BORROWED from
 * gltf_begin until gltf_end. */
typedef struct GltfChannel {
    int                clip;      /* which clip it belongs to (0 to clips - 1) */
    int                joint;     /* which joint it moves (unused for the weights: they are the mesh's) */
    GltfTarget         target;
    GltfInterpolation  interpolation;
    Uint32             keys;      /* 1 or more (a cubic spline: 2 or more) */
    const float       *times;
    const float       *values;
} GltfChannel;

/* One vertex as the caller hands it in. 'color' is 0..1 (red, green, blue,
 * alpha), stored as bytes (rounded; outside 0..1 clamped); ignored with no
 * colour. 'normal' should be length 1. */
typedef struct GltfVertex {
    float position[3];
    float normal[3];
    float color[4];
    float uv[2];          /* TEXCOORD_0 (with 'uv'): u across a picture, v down it, 0..1 */
    Uint8 joints[4];      /* JOINTS_0 (with 'skin'): four joints, each below the skin's count ... */
    float weights[4];     /* WEIGHTS_0: ... and their shares, adding up to 1 */
    float tangent[4];     /* TANGENT (with 'tangent'): the way u grows (length 1), w +1 or -1 (glTF's handedness);
                           * last, so a vertex written out in order before it was added still reads the same */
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
    bool        uv;                              /* write TEXCOORD_0 */
    bool        tangent;                         /* write TANGENT */
    bool        materials;                       /* a material a primitive: */
    GltfMaterial material[GLTF_PRIMITIVES_MAX];  /* ... each primitive's (a picture in it needs 'uv') */
    int         pictures;                        /* 0 to GLTF_PICTURES_MAX: the pictures the materials read */
    GltfPicture picture[GLTF_PICTURES_MAX];
    bool        skin;                            /* write JOINTS_0 and WEIGHTS_0, the joints and the skin */
    int         joints;                          /* 0 to GLTF_JOINTS_MAX (1 or more with 'skin') */
    GltfJoint   joint[GLTF_JOINTS_MAX];
    int         clips;                           /* 0 to GLTF_CLIPS_MAX */
    char        clip_name[GLTF_CLIPS_MAX][GLTF_NAME_MAX];
    int         channels;                        /* 0 to GLTF_CHANNELS_MAX (each in a clip) */
    GltfChannel channel[GLTF_CHANNELS_MAX];
    int         targets;                         /* 0 to GLTF_TARGETS_MAX morph targets, every primitive the same */
    char        target_name[GLTF_TARGETS_MAX][GLTF_NAME_MAX];   /* the mesh's extras.targetNames ("": none of its own) */
    float       target_weight[GLTF_TARGETS_MAX];                /* the mesh's default weights */
    const float *target_delta[GLTF_PRIMITIVES_MAX][GLTF_TARGETS_MAX];   /* BORROWED until gltf_end: each primitive's
                                                  * target, vertices x GLTF_TARGET_FLOATS; NULL: all zero */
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
