/* =============================================================================
 * systems/gltf_write_internal.h: what the glTF writer's two files share
 *
 * PRIVATE to systems/gltf_write.c (the bytes, the calls) and
 * systems/gltf_write_json.c (the JSON chunk's text). A program uses
 * systems/gltf_write.h. The layout of the file follows from the
 * description alone, so both files work it out from the same functions
 * here: how many bytes a vertex takes, where each attribute sits in it,
 * how many accessors and buffer views each part has.
 * ============================================================================= */
#pragma once

#include "systems/gltf_write.h"

enum {
    GLTF_W_FLOAT = 5126, GLTF_W_UBYTE = 5121, GLTF_W_UINT = 5125,   /* glTF's componentType numbers (OpenGL's) */
    GLTF_W_ARRAY_BUFFER = 34962, GLTF_W_ELEMENT_ARRAY_BUFFER = 34963,
    GLTF_W_TRIANGLES = 4,
};

/* Where each attribute starts in one vertex, and the vertex's bytes (all
 * multiples of 4). An attribute the description leaves out has offset 0
 * and is not written. */
typedef struct GltfLayout {
    Uint32 color, uv, joints, weights, tangent;
    Uint32 stride;
} GltfLayout;

GltfLayout gltf_layout(const GltfDesc *d);

/* The numbers a channel's key holds: 3 or 4 (or the description's targets,
 * for the weights), times 3 for a cubic spline. */
Uint32 gltf_channel_floats(const GltfDesc *d, const GltfChannel *c);

/* The bytes of the small blocks written at gltf_end, after every
 * primitive: the inverse bind matrices, then each channel's times and
 * values, then each primitive's targets' deltas (GLTF_TARGET_FLOATS floats
 * a vertex, primitive after primitive, target after target), then the
 * picture padded to a multiple of 4. */
Uint64 gltf_tail_length(const GltfDesc *d);

/* The bytes of every primitive's vertices and numbers together. */
Uint64 gltf_primitives_length(const GltfDesc *d);

/* The whole JSON into 'out' ('worst': every min and max at its widest, for
 * the room). Its length, or 0 if it did not fit. */
size_t gltf_make_json(const GltfWriter *w, bool worst, char *out, size_t size);
