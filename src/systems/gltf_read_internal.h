/* =============================================================================
 * systems/gltf_read_internal.h: what the glTF reader's files share
 *
 * PRIVATE to systems/gltf_read.c (the file, the parts),
 * systems/gltf_read_material.c (the materials and their pictures),
 * systems/gltf_read_skin.c (the skeleton and the clips) and
 * systems/gltf_read_morph.c (the morph targets). A program uses
 * systems/gltf_read.h. Both work on cgltf's parsed data (BORROWED: freed by
 * gltf_read.c once the model is copied out) and write into the GltfModel.
 * ============================================================================= */
#pragma once

#include "systems/gltf_read.h"
#include "third_party/cgltf.h"

/* The skin being read: which cgltf skin, and each of its joints' place in
 * the model's order (parents first); and the mesh whose morph targets are read. */
typedef struct GltfSkinMap {
    const cgltf_skin *skin;                        /* BORROWED: NULL, no skin */
    int               order[GLTF_MODEL_MAX_JOINTS];   /* the skin's joint i is the model's joint order[i] */
    const cgltf_mesh *morph;                       /* BORROWED: NULL, no targets read */
} GltfSkinMap;

/* Picks the first skin a mesh node uses and reads its joints into m->joints
 * (allocated) in an order where parents come first; fills 'map'. False
 * (logged) when the skin has more than GLTF_MODEL_MAX_JOINTS joints or no
 * memory. True with no skin at all (map->skin NULL). */
bool gltf_read_skeleton(GltfModel *m, const cgltf_data *data, GltfSkinMap *map);

/* Reads every animation's channels that move a joint of 'map''s skin, or
 * the weights of map->morph's targets (m->target_count already read), into
 * m->clips and m->channels (allocated). False (logged) past the limits or
 * with no memory. */
bool gltf_read_clips(GltfModel *m, const cgltf_data *data, const GltfSkinMap *map);

/* The model's joint for cgltf node 'node', or -1 when it is not one. */
int gltf_skin_joint_of(const GltfSkinMap *map, const cgltf_node *node);

/* Copies 'name' (may be NULL) into 'out', cut to GLTF_MODEL_NAME_MAX - 1. */
void gltf_read_name(char out[GLTF_MODEL_NAME_MAX], const char *name);

/* Picks the mesh whose targets are read: the first of 'nodes' ('count' of
 * them, the scene's) with targets. Fills m->target_count, its names and
 * default weights, and map->morph; counts the targets left out in
 * m->skipped_targets (another mesh's; a mesh of more than
 * GLTF_MODEL_MAX_TARGETS: none read). Logs what is left out. */
void gltf_read_morph_choose(GltfModel *m, const cgltf_node *const *nodes, int count, GltfSkinMap *map);

/* Part 'part' (its vertices read, not yet placed) of primitive 'prim' of
 * mesh 'mesh': its targets' deltas into part->targets (allocated) when the
 * mesh is map->morph, else nothing. False only with no memory. */
bool gltf_read_part_targets(GltfModelPart *part, const GltfModel *m, const cgltf_mesh *mesh, const cgltf_primitive *prim,
                            const GltfSkinMap *map, int target_count);

/* A still part's deltas moved into the model's space by its node's world
 * matrix 'w' (as its points and normals are next: call it before they are,
 * while the normals are as the file gave them, length 1). */
void gltf_read_place_targets(GltfModelPart *part, int target_count, const float *w);

/* The cofactor matrix of the 3 x 3 part of 'w' (c[column][row]: the inverse
 * transpose times the determinant) and the determinant's sign. */
void gltf_read_cofactor(const float *w, float c[3][3], float *sign);

/* cgltf's options with SDL's allocator and file reading ('files': a file
 * beside the model may be read; a model read from memory reads none). */
cgltf_options gltf_read_options(bool files);

/* Reads every material of 'data' into m->materials (allocated): their
 * numbers and their pictures, decoded ('path': the model's file, for a
 * picture beside it; NULL: read from memory). False (logged) past
 * GLTF_MODEL_MAX_MATERIALS or with no memory; a picture that cannot be
 * decoded leaves its slot empty (logged), never a failure. */
bool gltf_read_materials(GltfModel *m, const cgltf_data *data, const char *path);
