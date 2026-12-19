/* =============================================================================
 * render3d/depth3d_mesh.h: retained meshes, drawn many times by instancing
 *
 * OPTIONAL, beside the streamed vertices of render3d/depth3d.h: a game that
 * never calls depth3_mesh_init pays nothing (no pipeline, no buffer).
 *
 * WHY. The lit pass's own vertices are written by the CPU every frame and
 * copied to the GPU again (depth3_polygon, the shapes): fine for what moves
 * or changes, wasteful for what does not. A rock drawn 700 times is the same
 * few hundred vertices 700 times, rebuilt and re-sent every frame. A MESH is
 * made ONCE from an array of Depth3Vertex and kept in a GPU buffer of its
 * own; each frame the game only says where its copies go (an INSTANCE: a
 * place, three axes, a tint and a glow, optionally a glow colour and a
 * see-through, 80 bytes on the GPU), and depth3_end draws all
 * the copies of one mesh in ONE draw ("instancing"): the GPU repeats the
 * mesh for each instance, moving every vertex by that instance's transform.
 *
 * THE TRANSFORM (Depth3Instance): a vertex p of the mesh goes to
 *     pos + x * p.x + y * p.y + z * p.z
 * so x, y and z are where the mesh's own axes go, and their lengths scale it
 * (any 3 x 3 basis: turned, scaled, stretched, even mirrored). Its NORMAL is
 * moved by the inverse transpose of that basis (worked out in the shader by
 * cross products, so it stays at right angles to the surface under a
 * stretch), then made length 1. The albedo is times 'tint', the glow times
 * 'glow'. A GLOW COLOUR (zero by default) makes the glow that colour
 * instead of the tinted albedo's, so a lit window, a lamp's bulb or a hit
 * flash glows in its own colour while the surface keeps its tint (and such a
 * copy keeps casting its shadow, whatever its glow). A SEE-THROUGH (0 by
 * default) leaves out that share of the copy's pixels, as
 * depth3_set_see_through does for streamed faces.
 *
 * PATTERNS: by default patterns and detail pictures are placed by the WORLD
 * position (engine_depth3d.frag): each copy of a rock shows a different patch
 * of the rock pattern, and a moving copy's pattern slides over it. An
 * ANCHORED mesh (depth3_mesh_set_anchored) has them placed in its OWN space
 * instead (the vertices as made, before any instance moves, turns or
 * scales it), so they stay put on it wherever it is drawn and every copy
 * shows the same: a station in orbit keeps its plating, and a world drawn
 * relative to a moving eye (render3d/depth3d.h, "WORLDS LARGER THAN FLOATS")
 * does not slide its patterns about. Known limits: an anchored pattern
 * follows the copy's scale (a copy at scale 2 has panels twice as large);
 * animated patterns (lava, the glass's ripple) and the sky stay placed by
 * the world and by time, as before.
 *
 * MAKING A MESH from shape code: draw it into a COLLECTING pass
 * (depth3_begin_collect) round the origin, then give those vertices to
 * depth3_mesh_init. Anything that draws into a Depth3 (props3_rock, the
 * shapes) can make a mesh that way.
 *
 * SHADOWS: an instance added before depth3_end_casters casts a shadow, one
 * added after does not (as streamed vertices); all are drawn in the shadow
 * pass by instancing too. A vertex that would not cast streamed (the sky,
 * glow above 0.5, see-through above a half) does not cast here either.
 *
 * OWNERSHIP AND LIFETIME: the caller owns the Depth3Mesh struct; the mesh
 * owns its GPU buffer and a CPU copy of its vertices (52 bytes each:
 * kept so a collecting pass can draw it, and the tests can count it), both
 * freed by depth3_mesh_release. It borrows the pass's device: release it
 * before depth3_shutdown. A mesh must stay alive until the depth3_end of
 * every frame it was drawn in (the pass keeps a pointer to it until then).
 * The instance list is fixed (DEPTH3_MAX_INSTANCES a frame, allocated once
 * with the first mesh): no allocation per frame.
 *
 * CULLING (render3d/depth3d_cull.h): depth3_mesh_init puts a sphere round
 * the mesh; depth3_end places it with each copy and leaves the copy out of
 * every pass that cannot show it: the main pass when it is outside the
 * camera's view, a shadow map when it is outside that map or its shadow
 * cannot fall on anything in view. A copy may also be given a REACH
 * (depth3_mesh_draw_reach): drawn only within a distance of the eye, or
 * while it spans enough pixels; a game picks a simpler mesh far off with
 * depth3_instance_bounds and depth3_projected_radius. A collecting pass
 * culls nothing: it writes every copy, so tests count them as before.
 *
 * REFILLING (depth3_mesh_init_room, depth3_mesh_refill): a mesh may be
 * made with ROOM for a number of vertices and filled, then filled again
 * with others, as often as needed. Its buffer and CPU copy are made once,
 * at their full size, so a refill allocates nothing: a fixed POOL of such
 * meshes is how a game streams geometry that changes now and then (the
 * patches of a planet refined round the eye, ground built as it comes into
 * view) without allocating in its loop. A refill goes to the GPU on a
 * command buffer of its own, submitted at once; the buffer is CYCLED, so a
 * frame still on the GPU keeps drawing the old vertices.
 *
 * SHARED INDICES (Depth3Indices, depth3_mesh_init_room_indexed): a mesh's
 * triangles may be given as a list of vertex numbers instead of three
 * vertices each, so a vertex shared by six triangles (a grid's) is kept and
 * run through the vertex shader once, not six times. Many meshes of one
 * layout (every patch of a planet is the same grid) share ONE list, made
 * once; each mesh holds only its own vertices. Such a room drawn on a GPU
 * pass keeps NO CPU copy of its vertices (nothing on a GPU pass reads it):
 * a streamed mesh costs its GPU buffer only.
 *
 * WRITTEN ON THE GPU (below): a mesh whose vertices a compute shader writes
 * (a heightfield), and runs of copies whose instances a compute shader
 * writes (grains by the hundred thousand), drawn with nothing listed by the
 * CPU per copy.
 *
 * TESTS AND HEADLESS: on a collecting pass, or one with no GPU, a mesh is
 * its CPU copy only, and depth3_mesh_draw into a collecting pass writes the
 * moved vertices (depth3_instance_vertex, the shader's arithmetic on the
 * CPU) into the caller's array, counted and checked like any others.
 *
 * Example (as a game's rocks would use it):
 *     static Depth3Vertex shape[4096];            // built once, round the origin
 *     Depth3 collect;
 *     depth3_begin_collect(&collect, shape, 4096);
 *     (void)depth3_begin(&collect, NULL);
 *     shape_box(&collect, vec3(0, 0, 0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1), vec3(0.5f, 0.3f, 0.4f), grey);
 *     static Depth3Mesh rock;                     // the game's, for the run
 *     (void)depth3_mesh_init(&rock, &g_pass, shape, collect.count);
 *     depth3_mesh_set_anchored(&rock, true);       // optional: its pattern rides with every copy
 *     // or a room, filled now and again (a planet's patch: planet_patch is the game's):
 *     static Depth3Mesh patch;
 *     (void)depth3_mesh_init_room(&patch, &g_pass, 6912);
 *     (void)depth3_mesh_refill(&patch, &g_pass, built, planet_patch(built, face, level, i, j));
 *     // each frame, between depth3_begin and depth3_end:
 *     for (int i = 0; i < rock_count; i++) {
 *         const Depth3Instance at = depth3_instance(rocks[i].pos, rocks[i].yaw, rocks[i].size);
 *         depth3_mesh_draw(&g_pass, &rock, &at);
 *     }
 *     depth3_mesh_release(&rock);                 // in the GPU shutdown hook, before depth3_shutdown
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"

/* Instances a frame, all meshes together. Each is 80 bytes on the GPU, and
 * the GPU buffer has room for every one in each of the three passes (the
 * main pass and the two shadow maps: each pass's are copied apart, for
 * culling): 3 x 32768 x 80 bytes = 7.9 MB, the same again for the transfer
 * buffer that fills it, and about 4 MB for the list on the CPU. All made
 * once, by the pass's first mesh; a game with no meshes pays nothing. */
enum { DEPTH3_MAX_INSTANCES = 32768 };   /* a 4 km city: buildings, windows, lamps, ground tiles (8192 before 0.33) */

/* Triangles as vertex numbers (16-bit), shared by the meshes drawn through
 * it. The caller owns the struct (a static or a field, never copied while
 * in use); it owns its GPU buffer and a CPU copy of the numbers (for
 * collecting passes), both freed by depth3_indices_release, which comes
 * after every mesh drawn through it is released, and before depth3_shutdown.
 * Zeroed: none. */
typedef struct Depth3Indices {
    SDL_GPUDevice *gpu;       /* BORROWED: the pass's device (NULL: CPU only) */
    SDL_GPUBuffer *buffer;    /* OWNED: the numbers on the GPU (NULL when CPU only) */
    Uint16        *indices;   /* OWNED: the CPU copy, 'count' of them */
    Uint32         count;     /* numbers: three a triangle */
    Uint32         highest;   /* the highest vertex number used: a mesh drawn through it needs more vertices than this */
} Depth3Indices;

/* A mesh kept on the GPU. The caller owns the struct (a static or a field;
 * never copied while in use); its fields are the mesh's own: read them,
 * change nothing. Zeroed by a failed depth3_mesh_init and by
 * depth3_mesh_release, so a zeroed mesh is a safe "nothing". */
typedef struct Depth3Mesh {
    SDL_GPUDevice *gpu;        /* BORROWED: the pass's device (NULL: a CPU-only mesh) */
    SDL_GPUBuffer *buffer;     /* OWNED: the vertices on the GPU (NULL when CPU-only) */
    Depth3Vertex  *vertices;   /* OWNED: the CPU copy, 'count' of them (NULL: an indexed room on a GPU pass keeps none) */
    const Depth3Indices *indices;   /* BORROWED: its triangles as vertex numbers (NULL: every three vertices a triangle) */
    Uint32         count;      /* vertices: whole triangles, a multiple of 3, unless indexed (0: a room not filled yet) */
    Uint32         capacity;   /* the vertices it has room for: 'count' for depth3_mesh_init, more for a
                                * room (depth3_mesh_init_room) that depth3_mesh_refill fills */
    Uint32         id;         /* its number among the meshes made on its pass (1, 2, 3...): the order
                                * meshes are drawn in, the same every run (0: not a mesh) */
    Vec3           centre;     /* a sphere round every vertex, in the mesh's own space (for culling) ... */
    float          radius;     /* ... its centre (the middle of the vertices' box) and radius */
    bool           anchored;   /* its patterns are placed in its own space, not the world's (depth3_mesh_set_anchored; false as made) */
    bool           gpu_written;   /* its vertices are written by a compute shader (depth3_mesh_init_gpu_written): never refilled */
    Uint32         refills;    /* times depth3_mesh_refill filled it (a lamp's cached shadow of a copy is drawn again) */
} Depth3Mesh;

/* Where one copy of a mesh goes this frame, and how it is coloured (a
 * value, copied by depth3_mesh_draw). */
typedef struct Depth3Instance {
    Vec3  pos;        /* where the mesh's origin goes */
    Vec3  x, y, z;    /* where its axes go; their lengths are its scale along each */
    Color tint;       /* its albedo times r, g, b (1, 1, 1: as made; a is unused) */
    float glow;       /* its emissive times this (1: as made) */
} Depth3Instance;

/* More about how one copy looks (depth3_mesh_draw_look; a value, copied).
 * All zero: exactly depth3_mesh_draw. On purpose a struct of its own
 * rather than more fields in Depth3Instance: games fill that one with
 * positional initialisers, which would then warn (-Wmissing-field-initializers). */
typedef struct Depth3InstanceLook {
    Color glow_color;    /* 0, 0, 0: the glow is the tinted albedo's colour, as made. Else the glow (the mesh's
                          * emissive times the instance's 'glow') is THIS colour (HDR), the tint stays on the
                          * surface, and the copy casts its shadow whatever its glow; a is unused */
    float see_through;   /* 0 = solid .. 1 = gone: screen-door see-through over the mesh's own (as
                          * depth3_set_see_through); over a half, no shadow */
} Depth3InstanceLook;

/* Makes 'm' (out: zeroed first) from 'count' vertices (whole triangles: a
 * multiple of 3, at least 3, at most DEPTH3_MAX_VERTICES), COPIED: the
 * caller's array may go after the call. On a pass with a GPU it is uploaded
 * into a buffer of its own (the first mesh also makes the pass's mesh
 * pipeline and instance buffers); on a collecting pass or one with no GPU
 * it is the CPU copy only. 'd' is BORROWED for the call. Allocates (once:
 * call it at set-up, not every frame). False (logged, 'm' zeroed): bad
 * arguments, no memory, or the GPU refused. */
bool depth3_mesh_init(Depth3Mesh *m, Depth3 *d, const Depth3Vertex *vertices, Uint32 count);

/* Makes 'm' (out: zeroed first) with ROOM for 'capacity' vertices (a
 * multiple of 3, 3 to DEPTH3_MAX_VERTICES) and none in it yet: its buffer
 * (on a pass with a GPU) and its CPU copy are made now, at their full size,
 * and it takes its number (id) now. Until depth3_mesh_refill fills it, its
 * count is 0 and drawing it is refused (counted in instances_dropped).
 * Allocates (once: at set-up). False (logged, 'm' zeroed): as
 * depth3_mesh_init. */
bool depth3_mesh_init_room(Depth3Mesh *m, Depth3 *d, Uint32 capacity);

/* Makes 'ix' (out: zeroed first) from 'count' vertex numbers (three a
 * triangle, 3 to DEPTH3_MAX_VERTICES), COPIED: on a pass with a GPU into a
 * buffer of its own, and always into a CPU copy. Allocates (once). False
 * (logged, 'ix' zeroed): bad arguments, no memory, or the GPU refused. */
bool depth3_indices_init(Depth3Indices *ix, Depth3 *d, const Uint16 *indices, Uint32 count);

/* Frees the numbers and zeroes 'ix'; safe on a zeroed one, and twice. */
void depth3_indices_release(Depth3Indices *ix);

/* depth3_mesh_init_room for a mesh drawn through the shared numbers 'ix'
 * (BORROWED: it must outlive the mesh): room for 'capacity' vertices (more
 * than ix->highest, at most 65536), filled by depth3_mesh_refill with any
 * count above ix->highest (no multiple of 3 needed). On a pass with a GPU
 * it keeps no CPU copy; on a collecting pass, or one with no GPU, it does,
 * and drawing it there writes its triangles out in full (ix->count
 * vertices). False (logged, 'm' zeroed) as depth3_mesh_init_room, or when
 * the room is too small for the numbers. */
bool depth3_mesh_init_room_indexed(Depth3Mesh *m, Depth3 *d, Uint32 capacity, const Depth3Indices *ix);

/* Replaces all of the vertices of 'm' with 'count' new ones (whole
 * triangles, 3 to m->capacity; for an indexed room, more than its
 * numbers' highest), COPIED: into its CPU copy and, when it has
 * a buffer, into that, on a command buffer of its own submitted now (so it
 * runs before the frame drawn next); its culling sphere is worked out
 * again. Allocates nothing. 'd' is the pass it was made on, borrowed for
 * the call. Refill a mesh BEFORE drawing it in a frame, not after: a copy
 * already in this frame's list keeps the old sphere. Works on any mesh,
 * one made by depth3_mesh_init too (its room is what it was made with).
 * False (logged, 'm' unchanged): bad arguments, more than its room, a
 * different pass's device, or the GPU refused (then its CPU copy has the
 * new vertices and the GPU the old: refill it again). */
bool depth3_mesh_refill(Depth3Mesh *m, Depth3 *d, const Depth3Vertex *vertices, Uint32 count);

/* ANCHORS the patterns of 'm' (on: true) or places them by the world again
 * (false, as every mesh is made): an anchored mesh's patterns are placed in
 * the mesh's OWN space (the vertices as made, before any instance moves,
 * turns or scales it), so they stay put on it wherever it is drawn and
 * every copy shows the same. Set it after depth3_mesh_init (which zeroes
 * the mesh); a refill keeps it. Change it outside a frame or before the
 * mesh's first copy of one (depth3_end reads it when it draws the mesh).
 * On purpose a property of the mesh, not of a copy: each mesh's copies are
 * drawn together in one instanced draw. Costs nothing per copy. */
void depth3_mesh_set_anchored(Depth3Mesh *m, bool on);

/* Frees the mesh's buffer and CPU copy and zeroes 'm'; safe on a zeroed mesh, and twice. */
void depth3_mesh_release(Depth3Mesh *m);

/* An instance at 'pos' turned 'yaw' about y (0: the mesh's +z faces +z, a
 * quarter turn: +x, as frame3_yaw and the camera), 'scale' times its size,
 * white tint, glow 1. */
Depth3Instance depth3_instance(Vec3 pos, float yaw, float scale);

/* Vertex 'v' of a mesh as instance 'in' draws it: moved, its normal turned
 * (the inverse transpose, length 1), its albedo tinted, its glow scaled,
 * its see-through joined with the look's (1 - (1 - a)(1 - b)); the
 * pattern as it was. The same arithmetic as engine_depth3d_mesh.vert: a
 * collecting pass draws with it, tests check it. 'look' may be NULL (none);
 * on purpose a Depth3Vertex has no glow colour, so here the glow keeps the
 * albedo's colour. */
Depth3Vertex depth3_instance_vertex_look(const Depth3Instance *in, const Depth3InstanceLook *look, const Depth3Vertex *v);
/* depth3_instance_vertex_look with no look. */
Depth3Vertex depth3_instance_vertex(const Depth3Instance *in, const Depth3Vertex *v);

/* How far a copy is drawn (depth3_mesh_draw_reach; a value, copied). A
 * zero leaves that limit out. Both apply to the shadow maps too, so a copy
 * gone from the picture leaves no shadow behind. */
typedef struct Depth3Reach {
    float max_distance;   /* drawn while its sphere's centre is at most this far from the eye */
    float min_pixels;     /* drawn while its sphere's radius spans at least this many game pixels (depth3_projected_radius) */
} Depth3Reach;

/* The sphere round copy 'in' of 'm' in the world: its centre (out) and
 * radius (returned), as the culling places it. With
 * depth3_projected_radius, how a game picks a level of detail. */
float depth3_instance_bounds(const Depth3Mesh *m, const Depth3Instance *in, Vec3 *centre);

/* Adds one copy of 'm' this frame (between depth3_begin and depth3_end), as
 * 'in' places it ('m' must stay alive until depth3_end; 'in' is copied). A
 * copy added after depth3_end_casters casts no shadow. On a collecting pass
 * its vertices are written, moved, into the caller's array (all, or none
 * and counted in 'dropped'). Refused, counted in d->instances_dropped:
 * outside a frame, an empty mesh, a CPU-only mesh on a GPU pass, or the
 * frame's list is full. */
void depth3_mesh_draw(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in);

/* depth3_mesh_draw with a reach: the copy is left out of every pass when
 * it is farther than reach->max_distance or spans fewer than
 * reach->min_pixels ('reach' copied; NULL: no limit, as depth3_mesh_draw).
 * A collecting pass ignores the reach (it has no eye) and writes the copy. */
void depth3_mesh_draw_reach(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in, const Depth3Reach *reach);
/* The same, with a glow colour and a see-through of the copy's own ('look'
 * copied; NULL or all zero: depth3_mesh_draw). A lamp's bulb glowing in its
 * light's colour, a lit window, a ghost fading out, a hit flash. */
void depth3_mesh_draw_look(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in, const Depth3InstanceLook *look);
/* Both at once: a reach (NULL: none) and a look (NULL: none), each copied. A
 * lamp whose head glows and that is left out past a distance, a lit window
 * that goes when it is a few pixels across. The other three calls are this
 * one with NULLs. */
void depth3_mesh_draw_reach_look(Depth3 *d, const Depth3Mesh *m, const Depth3Instance *in, const Depth3Reach *reach,
                                 const Depth3InstanceLook *look);

/* ---- WRITTEN ON THE GPU ---------------------------------------------------------
 *
 * GPU first: what a compute shader simulates should be drawn from where it
 * already is, with nothing listed by the CPU per item per frame. Two ways a
 * retained mesh takes its numbers straight from the GPU:
 *
 * A GPU-WRITTEN MESH (depth3_mesh_init_gpu_written): a room whose vertex
 * buffer a compute shader may write (it is made as a vertex buffer AND a
 * read-write storage buffer): a heightfield whose heights a shader works out
 * every frame (a vibrating plate, a sea, a cloth), drawn and lit like any
 * mesh, through shared indices (the grid's triangles, made once). The
 * shader writes whole Depth3Vertex values (std430: twelve floats each, in
 * the struct's order: x y z, nx ny nz, r g b, emissive, pattern,
 * see_through), all 'capacity' of them, before the frame that draws it
 * (render/gpu_compute.h: in 'prepare' or a draw function, before
 * depth3_begin). The CPU never knows the vertices, so the caller gives the
 * sphere round every place they can reach (for culling). It is never
 * refilled (depth3_mesh_refill refuses it). Headless (a collecting pass or
 * no GPU) it is its CPU copy only: zeroed vertices, drawn as nothing seen.
 *
 * GPU-WRITTEN INSTANCES (depth3_instances_buffer_create, depth3_mesh_draw_gpu):
 * a buffer of Depth3GpuInstance (the 80 bytes a copy is on the GPU) that a
 * compute shader fills (grains of sand, a swarm, debris), and ONE call a
 * frame that draws 'count' of them of one mesh: one instanced draw in the
 * main pass, and one in each shadow map if it was added before
 * depth3_end_casters. The run is culled as a whole by a sphere the caller
 * gives (round every copy). Nothing is sorted or copied: the copies are
 * drawn in the buffer's order, which is the shader's. At most
 * DEPTH3_MAX_GPU_RUNS runs a frame (the pass's fixed list, Depth3.gpu_runs);
 * a collecting pass keeps the list (a test reads it) and writes no vertices.
 *
 * ORDER: the GPU must be done writing before the frame reads. SDL_GPU sees
 * that by itself when the compute pass is recorded on the frame's command
 * buffer before depth3_end (it waits for the writes before the reads).
 *
 * OWNERSHIP: the mesh as any room (depth3_mesh_release); the instance
 * buffer is the CALLER's (depth3_instances_buffer_release before the pass
 * is shut down), BORROWED by a run until its frame is drawn. */

/* One copy as the GPU reads it: five vec4 (engine_depth3d_mesh.vert's
 * inst_ inputs), what a compute shader writes for each copy (std430: twenty
 * floats in this order). */
typedef struct Depth3GpuInstance {
    float pos[3], glow;            /* where the mesh's origin goes; its emissive times this */
    float x[3], tint_r;            /* where the mesh's x axis goes (its length: the scale); the albedo's red times this */
    float y[3], tint_g;            /* ... its y axis; green */
    float z[3], tint_b;            /* ... its z axis; blue */
    float glow_rgb[3], see_through;   /* its own glow colour (0: the albedo's), its see-through (0: solid) */
} Depth3GpuInstance;
_Static_assert(sizeof(Depth3GpuInstance) == 80, "engine_depth3d_mesh.vert: an instance is five vec4");

/* An instance (and its look: NULL for none) as the GPU reads it: what
 * depth3_mesh_draw_look puts in the pass's own buffer. Pure. */
Depth3GpuInstance depth3_gpu_instance(const Depth3Instance *in, const Depth3InstanceLook *look);

/* depth3_mesh_init_room_indexed for a mesh a compute shader writes: room
 * for 'capacity' vertices (more than ix->highest, at most 65536), drawn
 * through 'ix' (BORROWED: it must outlive the mesh), its buffer usable as a
 * read-write storage buffer (m->buffer: bind it in GpuComputeBinds), its
 * count 'capacity' at once (the shader fills them all), and the sphere
 * 'centre', 'radius' (the mesh's own space) round every place a vertex can
 * reach. Allocates once. False (logged, 'm' zeroed): bad arguments, or the
 * GPU refused. */
bool depth3_mesh_init_gpu_written(Depth3Mesh *m, Depth3 *d, Uint32 capacity, const Depth3Indices *ix, Vec3 centre,
                                  float radius);

/* A buffer for 'count' instances (1 to 4,194,304: 320 MB) on d's device,
 * which the pass reads as instances and a compute shader may read and write.
 * Contents undefined until filled. OWNED by the caller:
 * depth3_instances_buffer_release. NULL (logged) on failure or with no GPU. */
SDL_GPUBuffer *depth3_instances_buffer_create(Depth3 *d, Uint32 count);

/* Releases a buffer made by depth3_instances_buffer_create (safe on NULL). */
void depth3_instances_buffer_release(Depth3 *d, SDL_GPUBuffer *buffer);

/* Fills the buffer's first 'count' instances from the CPU (copied at once
 * on a command buffer of its own; the buffer is cycled, so a frame still on
 * the GPU keeps the old ones). For a start or a test; a compute shader is
 * the usual writer. False (logged) on failure or with no GPU. */
bool depth3_instances_upload(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 count, const Depth3GpuInstance *instances);

/* Adds a RUN this frame (between depth3_begin and depth3_end): copies
 * 'first' to 'first + count' of 'instances' (BORROWED until the frame is
 * drawn; NULL on a pass with no GPU is kept and draws nothing) of mesh 'm'
 * (alive until depth3_end), all inside the sphere 'centre', 'radius' (the
 * world). It casts shadows if added before depth3_end_casters. False when
 * refused (counted in d->instances_dropped): outside a frame, a mesh with
 * no vertices, no copies, or the frame's DEPTH3_MAX_GPU_RUNS taken. */
bool depth3_mesh_draw_gpu(Depth3 *d, const Depth3Mesh *m, SDL_GPUBuffer *instances, Uint32 first, Uint32 count,
                          Vec3 centre, float radius);
