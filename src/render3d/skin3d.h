/* =============================================================================
 * render3d/skin3d.h: skinned, animated models in the lit pass (bones, poses, GPU skinning)
 *
 * WHAT IT IS. A SKINNED mesh bends: each of its vertices follows up to four
 * BONES of a SKELETON, each by a WEIGHT (the four add up to one). A walking
 * person is ONE mesh whose thighs, shins and arms turn every frame; nothing
 * is cut into rigid parts, so knees and elbows bend without gaps. This
 * header holds the pieces every skinned thing needs: the skeleton and its
 * maths (pure, tested headless), the vertex and the mesh, and how a frame
 * draws many copies. The people and animals generators are in
 * render3d/skin3d_figure.h, their walk, run, idle and sit in
 * render3d/skin3d_gait.h.
 *
 * THE SKELETON (Skin3Skeleton). Bones in a fixed array, each with its
 * PARENT (an earlier bone: parents always come first, so one pass from the
 * first bone to the last places every bone after its parent) and its JOINT:
 * the point it turns about, in the mesh's own space, as the mesh was made
 * (the BIND pose). In the bind pose no bone is turned, so the bind
 * rotations are all "none" and only the joints need keeping.
 *
 * A POSE (Skin3Pose) turns each bone by a QUATERNION (Skin3Quat: a turn
 * kept as four numbers that blend smoothly and never lock up) relative to
 * its parent, and moves the root ('shift'). skin3_pose_matrices walks the
 * bones once and gives each its SKINNING MATRIX: the 3 x 4 matrix that
 * takes a point of the mesh as made to where that bone carries it now:
 *     world_i = R_i (p - joint_i) + P_i
 * where R_i is the bone's whole turn (its parent's times its own) and P_i
 * where its joint has gone. In the bind pose every matrix is the identity
 * (the tests check it). A vertex goes to the weighted sum of what its bones
 * make of it; its normal turns the same way and is made length 1 again.
 *
 * ON THE GPU (engine_depth3d_skin.vert, engine_shadow3d_skin.vert). The
 * mesh's vertices and triangles go to GPU buffers once (skin3_mesh_init).
 * Each frame a game PUTS poses and palettes into the frame's ROWS (one
 * storage buffer of vec4s, SKIN3_MAX_ROWS of them: three rows a bone, eight
 * a palette) and gets a HANDLE back; then each copy it draws names a mesh,
 * a place (a Depth3Instance, as retained meshes have) and the handles of
 * its pose and palette. depth3_end draws all the copies of one mesh in ONE
 * instanced draw: each instance reads its own slice of the rows. Many
 * copies may share one pose (a crowd far off walks in a few shared steps,
 * so the CPU poses a few skeletons, not thousands) and one palette.
 * Shadows are cast in both of the sun's maps, the copies culled per pass as
 * meshes are (render3d/depth3d_cull.h).
 *
 * PAINTS AND PALETTES. A vertex has its own colour and a PAINT slot: 0
 * keeps its colour, 1 .. SKIN3_PAINTS - 1 multiply it by that entry of the
 * copy's palette. So one body mesh is drawn in any clothes: the shirt is
 * slot 3, the trousers slot 4, and each person's palette says what colours
 * they are (skin3_figure.h names the slots its figures use).
 *
 * LEVELS OF DETAIL. A game makes each body at two or three levels (the
 * generators' 'lod': fewer sides, fewer rings) and picks one by distance,
 * with depth3_projected_radius; the farthest copies share a few poses
 * (above): no per-copy skinning work on the CPU, a rigid pose per group.
 * skin3_mesh_bake writes a posed copy as plain Depth3Vertex triangles, for
 * a retained mesh (render3d/depth3d_mesh.h) when a still figure is enough.
 *
 * OWNERSHIP AND LIFETIME. The caller owns every struct here. A Skin3Mesh
 * owns its GPU buffers and a CPU copy of its vertices and numbers (so a
 * collecting pass and the tests can draw it), freed by skin3_mesh_release,
 * which comes before depth3_shutdown (the mesh borrows the pass's device).
 * A mesh drawn in a frame must live until that frame's depth3_end. The
 * pass's skinning objects (pipelines, the frame's rows and instance list:
 * about 12 MB with the GPU's copies) are made ONCE, by the first skinned
 * mesh or the first pose put on a pass, and freed by depth3_shutdown: no
 * allocation per frame. A full frame refuses more (a handle of 0, a copy
 * counted in Skin3Stats.dropped) and never writes past its arrays.
 *
 * HEADLESS. On a collecting pass (depth3_begin_collect) skin3_draw writes
 * the posed triangles into the pass's array, skinned on the CPU by the
 * same arithmetic as the shader (skin3_vertex_posed), so tests count and
 * check them.
 *
 * Example (from labs/game/lab_people.c):
 *     static Skin3Mesh body;                    // the lab's, made once
 *     Skin3Skeleton skel;
 *     Skin3Build b;
 *     skin3_build_begin(&b, verts, SKIN3_FIGURE_MAX_VERTICES, numbers, SKIN3_FIGURE_MAX_INDICES);
 *     (void)skin3_human_build(&shape, 0, &skel, &b);
 *     (void)skin3_mesh_init(&body, d, b.vertices, b.vertex_count, b.indices, b.index_count);
 *     // each frame, between depth3_begin and depth3_end:
 *     Skin3Pose pose;
 *     skin3_human_pose(&skel, &gait, &motion, &pose);
 *     Skin3Matrix m[SKIN3_MAX_BONES];
 *     const int n = skin3_pose_matrices(&skel, &pose, m, SKIN3_MAX_BONES);
 *     const Uint32 posed = skin3_put_pose(d, m, n), paint = skin3_put_palette(d, &palette);
 *     skin3_draw(d, &body, &(Depth3Instance){ ... }, posed, paint);
 *     skin3_mesh_release(&body);               // in the GPU shutdown hook, before depth3_shutdown
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"   /* Depth3Instance: where a copy goes, as a retained mesh's */

/* The limits. Bones a skeleton (and a pose); weights a vertex; slots a
 * palette; copies a frame; rows a frame (vec4s: three a bone of a pose,
 * eight a palette: 262144 rows hold 5000 people of 17 bones with room to
 * spare); vertices and numbers a mesh (16-bit numbers). */
enum {
    SKIN3_MAX_BONES    = 32,
    SKIN3_MAX_POSE_BONES = 255,   /* matrices a pose PUT may have: a skeleton read from a file has more than a figure's */
    SKIN3_WEIGHTS      = 4,
    SKIN3_PAINTS       = 8,
    SKIN3_MAX_DRAWS    = 16384,
    SKIN3_MAX_ROWS     = 262144,
    SKIN3_ROWS_BONE    = 3,
    SKIN3_MAX_VERTICES = 65535,
    SKIN3_MAX_INDICES  = 3 * 65536,
};

/* A turn as a unit quaternion: (x, y, z) the axis times sin(angle / 2),
 * w cos(angle / 2). (0, 0, 0, 1) is no turn. A value. */
typedef struct Skin3Quat {
    float x, y, z, w;
} Skin3Quat;

/* A bone's skinning matrix: three rows of four, m[row * 4 + column]; the
 * first three columns turn, the fourth moves (a point p goes to
 * (row0 . (p, 1), row1 . (p, 1), row2 . (p, 1))). Three vec4 rows on the
 * GPU, as they are here. A value: 48 bytes. */
typedef struct Skin3Matrix {
    float m[12];
} Skin3Matrix;

/* One bone: its parent (an EARLIER bone's number, -1 for the root) and the
 * joint it turns about, in the mesh's own space as made. */
typedef struct Skin3Bone {
    int  parent;
    Vec3 joint;
} Skin3Bone;

/* A skeleton: 'count' bones in order, every parent before its children.
 * A value (about 0.5 KB): copy it freely. */
typedef struct Skin3Skeleton {
    Skin3Bone bones[SKIN3_MAX_BONES];
    int       count;
} Skin3Skeleton;

/* A pose: each bone's turn relative to its parent ('count' of them, as the
 * skeleton's) and how far the root has moved from its joint, in the mesh's
 * own space. A value. */
typedef struct Skin3Pose {
    Skin3Quat turn[SKIN3_MAX_BONES];
    Vec3      shift;
    int       count;
} Skin3Pose;

/* One vertex of a skinned mesh, 48 bytes, laid out as the shaders read it.
 * 'bone' and 'weight': up to four bones and their shares in 255ths (they
 * add up to exactly 255: skin3_vertex_weights); 'paint': the palette slot
 * (0: its own colour); 'pattern': the lit pass's pattern
 * (DEPTH3_PATTERN_..., 0 plain); 'spare' is 0. */
typedef struct Skin3Vertex {
    float x, y, z;        /* the point, in the mesh's own space as made (the bind pose) */
    float nx, ny, nz;     /* its normal, length 1 */
    float r, g, b;        /* its colour (times its paint's, when it has one) */
    Uint8 bone[SKIN3_WEIGHTS];
    Uint8 weight[SKIN3_WEIGHTS];
    Uint8 paint;
    Uint8 pattern;
    Uint8 spare[2];
} Skin3Vertex;
_Static_assert(sizeof(Skin3Vertex) == 48, "Skin3Vertex: 48 bytes, as engine_depth3d_skin.vert reads it");

/* A copy's colours by slot: paint[k] times the colour of a vertex with
 * paint k (paint[0] is never read). A value. */
typedef struct Skin3Palette {
    Color paint[SKIN3_PAINTS];
} Skin3Palette;

/* A skinned mesh. The caller owns the struct (a static or a field; never
 * copied while in use); the fields are the mesh's own: read, never write.
 * Zeroed by a failed skin3_mesh_init and by skin3_mesh_release. */
typedef struct Skin3Mesh {
    SDL_GPUDevice *gpu;            /* BORROWED: the pass's device (NULL: a CPU-only mesh) */
    SDL_GPUBuffer *buffer;         /* OWNED: the vertices on the GPU */
    SDL_GPUBuffer *index_buffer;   /* OWNED: the numbers on the GPU */
    Skin3Vertex   *vertices;       /* OWNED: the CPU copy, vertex_count of them */
    Uint16        *indices;        /* OWNED: the CPU copy, index_count of them (three a triangle) */
    Uint32         vertex_count;
    Uint32         index_count;
    int            bones;          /* the highest bone a vertex names, plus one: a pose needs at least this many */
    Uint32         id;             /* 1, 2, 3... in the order meshes were made on the pass (the draw order) */
    Vec3           centre;         /* a sphere round the mesh in any pose it is likely to take (for culling) */
    float          radius;
} Skin3Mesh;

/* What the skinned copies of a frame used (skin3_stats). */
typedef struct Skin3Stats {
    Uint32 draws;      /* copies drawn this frame */
    Uint32 rows;       /* rows of the frame's storage used (of SKIN3_MAX_ROWS) */
    Uint32 dropped;    /* poses, palettes and copies refused this frame: should stay 0 */
    Uint32 in_main;    /* copies the culling left in the main pass (after depth3_end) */
} Skin3Stats;

/* ---- Turns ------------------------------------------------------------------- */

/* No turn. */
Skin3Quat skin3_quat_identity(void);
/* A turn of 'angle' radians about 'axis' (any length but 0; 0: no turn), right-handed. */
Skin3Quat skin3_quat_axis(Vec3 axis, float angle);
/* The turn 'b' then 'a' (a * b: b first, then a, as matrices multiply). */
Skin3Quat skin3_quat_mul(Skin3Quat a, Skin3Quat b);
/* 'v' turned by 'q'. */
Vec3 skin3_quat_rotate(Skin3Quat q, Vec3 v);
/* Between 'a' (t 0) and 'b' (t 1), the shorter way round, length 1 (a
 * normalised blend: smooth enough between poses a few tenths apart). */
Skin3Quat skin3_quat_blend(Skin3Quat a, Skin3Quat b, float t);

/* ---- Skeletons and poses ----------------------------------------------------- */

/* Empties 'skel'. */
void skin3_skeleton_clear(Skin3Skeleton *skel);
/* Adds a bone with 'parent' (-1, or an existing bone) turning about 'joint'.
 * Its number, or -1 (nothing added) when the skeleton is full or the parent
 * is not an earlier bone. */
int skin3_skeleton_add(Skin3Skeleton *skel, int parent, Vec3 joint);
/* True when every parent is an earlier bone (or -1 for the first) and the
 * count is within the limit. */
bool skin3_skeleton_valid(const Skin3Skeleton *skel);

/* The bind pose of 'skel' into 'out': every bone unturned, the root not moved. */
void skin3_pose_bind(Skin3Pose *out, const Skin3Skeleton *skel);
/* 'out' = 'a' blended towards 'b' by 't' (0: a, 1: b), bone by bone, the
 * shift too. 'out' may be 'a' or 'b'. The count is the smaller of theirs. */
void skin3_pose_blend(const Skin3Pose *a, const Skin3Pose *b, float t, Skin3Pose *out);
/* Each bone's skinning matrix for 'pose' of 'skel' into 'out' (an array of
 * at least 'room'); returns how many were written: the skeleton's count, or
 * 0 when 'room' is too small or the skeleton is not valid (nothing written
 * then). Bones the pose has no turn for keep their parent's. */
int skin3_pose_matrices(const Skin3Skeleton *skel, const Skin3Pose *pose, Skin3Matrix *out, int room);
/* Where bone 'bone' of 'skel' carries the point 'p' (in the mesh as made)
 * in 'pose': the joint of a hand, the top of a head (a hat, a held thing). */
Vec3 skin3_pose_point(const Skin3Skeleton *skel, const Skin3Pose *pose, int bone, Vec3 p);

/* The point 'p' moved by 'm'. */
Vec3 skin3_matrix_point(const Skin3Matrix *m, Vec3 p);
/* The direction 'v' turned by 'm' (no move). */
Vec3 skin3_matrix_dir(const Skin3Matrix *m, Vec3 v);

/* ---- Vertices and meshes ----------------------------------------------------- */

/* Sets the bones and weights of 'v' from 'count' (1 to 4) bones and their
 * shares (any non-negative numbers, not all 0): made to add up to exactly
 * 255, the largest share taking what rounding leaves; unused places get
 * bone 0, weight 0. All shares 0: the first bone takes everything. */
void skin3_vertex_weights(Skin3Vertex *v, const int *bones, const float *shares, int count);

/* Vertex 'v' skinned by 'matrices' (its bones' entries), coloured by
 * 'palette' (NULL: its own colour), then placed by 'in' (as
 * depth3_instance_vertex: moved, normal turned, tinted): the lit pass's
 * vertex, the arithmetic of engine_depth3d_skin.vert on the CPU. 'matrices'
 * NULL: the bind pose. */
Depth3Vertex skin3_vertex_posed(const Skin3Vertex *v, const Skin3Matrix *matrices, const Skin3Palette *palette,
                                const Depth3Instance *in);

/* Makes 'm' (out: zeroed first) from 'vertex_count' vertices and
 * 'index_count' numbers (three a triangle, each below vertex_count), both
 * COPIED. On a pass with a GPU they go to buffers of their own (the first
 * mesh also makes the pass's skinning objects); on a collecting pass, or
 * one with no GPU, the CPU copy is the mesh. 'd' is borrowed for the call.
 * Allocates (once: at set-up). False (logged, 'm' zeroed): bad arguments,
 * no memory, or the GPU refused. */
bool skin3_mesh_init(Skin3Mesh *m, Depth3 *d, const Skin3Vertex *vertices, Uint32 vertex_count, const Uint16 *indices,
                     Uint32 index_count);
/* Frees the mesh's buffers and copies and zeroes 'm'; safe on a zeroed mesh, and twice. */
void skin3_mesh_release(Skin3Mesh *m);

/* Writes the triangles of 'm' posed by 'matrices' (NULL: as made) and
 * coloured by 'palette' (NULL: its own colours) into 'out' as plain lit-pass
 * vertices, in the mesh's own space (three a triangle, index_count in
 * all). Returns how many were written: index_count, or 0 when 'room' is
 * too small (nothing written). A still figure for depth3_mesh_init. */
Uint32 skin3_mesh_bake(const Skin3Mesh *m, const Skin3Matrix *matrices, const Skin3Palette *palette, Depth3Vertex *out,
                       Uint32 room);

/* ---- A frame ------------------------------------------------------------------ */

/* Puts 'count' skinning matrices into this frame's rows (between
 * depth3_begin and depth3_end; COPIED). Returns the pose's HANDLE for
 * skin3_draw (any number of copies may share it), or 0 (counted in
 * dropped) outside a frame, with a count of 0 or above SKIN3_MAX_POSE_BONES
 * (a figure's poses have at most SKIN3_MAX_BONES; a skeleton read from a
 * file, render3d/depth3d_gltf.h, up to GLTF_MODEL_MAX_JOINTS), or
 * when the frame's rows are full. */
Uint32 skin3_put_pose(Depth3 *d, const Skin3Matrix *matrices, int count);
/* Puts a palette into this frame's rows (COPIED; eight rows). Its handle,
 * or 0 as skin3_put_pose. */
Uint32 skin3_put_palette(Depth3 *d, const Skin3Palette *palette);

/* Adds one copy of 'm' this frame, placed by 'in' (copied: its tint and
 * glow as a retained mesh's), posed by the pose handle 'pose' (0: as made)
 * and coloured by the palette handle 'palette' (0: its own colours). 'm'
 * must live until depth3_end. A copy added after depth3_end_casters casts
 * no shadow. On a collecting pass its triangles are written at once, skinned
 * on the CPU. Refused, counted in dropped: outside a frame, an empty mesh,
 * a CPU-only mesh on a GPU pass, a handle not of this frame, a pose with
 * fewer bones than the mesh names (Skin3Mesh.bones), or the list is full
 * (SKIN3_MAX_DRAWS). */
void skin3_draw(Depth3 *d, const Skin3Mesh *m, const Depth3Instance *in, Uint32 pose, Uint32 palette);

/* This frame's numbers so far (all zero before the first skinned mesh or pose on the pass). */
Skin3Stats skin3_stats(const Depth3 *d);
