/* =============================================================================
 * systems/worldrec_internal.h: what the World record's two files share
 * (not for callers: systems/worldrec.h is the interface)
 *
 *   worldrec.c         the columns of a description (the PLAN), writing
 *   worldrec_decode.c  reading a file's columns back into a World
 * ============================================================================= */
#pragma once

#include "systems/worldrec.h"

/* One column: a leaf of the description, where its elements lie in the
 * World and what shape they have. */
typedef struct WorldRecLeaf {
    char   path[WORLDREC_PATH_MAX];
    int    kind;                          /* a DescKind: never STRUCT or SKIP */
    size_t size;                          /* one element's bytes, in memory and in the file */
    int    dims;                          /* array levels, 0 for a single value */
    Uint32 len[WORLDREC_DIMS_MAX];        /* each level's length */
    size_t stride[WORLDREC_DIMS_MAX];     /* each level's step in bytes, in memory */
    size_t offset;                        /* the first element's offset from the World's start */
} WorldRecLeaf;

/* The columns of a description. 'leaves' is OWNED (SDL_free it with
 * worldrec_plan_free); 'ok' false when a path or a nesting did not fit. */
typedef struct WorldRecPlan {
    WorldRecLeaf *leaves;
    int           count, cap;
    bool          ok;
    SaveWhy      *why;   /* BORROWED: where a failure is told */
} WorldRecPlan;

/* Makes the plan of 't' (every leaf but DESC_SKIP and DESC_CACHE fields). */
bool worldrec_plan(const DescType *t, WorldRecPlan *p, SaveWhy *why);

void worldrec_plan_free(WorldRecPlan *p);

/* How many elements a leaf (or a file's column) of this shape has. */
size_t worldrec_elements(int dims, const Uint32 *len);

/* The memory address of element 'e' (counted with the last level fastest)
 * of a leaf whose shape is 'len' in the World at 'obj'. 'shape' may be a
 * smaller shape (a file's), mapped onto the leaf's at the same indices. */
size_t worldrec_element_offset(const WorldRecLeaf *l, int dims, const Uint32 *shape, size_t e);

/* Reads the 'n'-byte unsigned number at 'p' (memory, any n of 1, 2, 4, 8),
 * and writes one. */
Uint64 worldrec_mem_get(const void *p, size_t n);
void worldrec_mem_put(void *p, size_t n, Uint64 v);
