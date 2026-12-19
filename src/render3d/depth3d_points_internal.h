/* =============================================================================
 * render3d/depth3d_points_internal.h: what the point sets' files share with the pass
 *
 * PRIVATE to the lit pass: depth3d_points.c (the list, the pure pieces, the
 * buffers), depth3d_points_gpu.c (the pipeline and the draw), depth3d.c and
 * depth3d_blend_gpu.c (which call the hooks below) include it, and the
 * points' test (for the uniform block's packing); a game uses
 * render3d/depth3d_points.h only.
 *
 * OWNERSHIP: the struct is the Depth3's (d->points), allocated by the first
 * set a pass is given and freed by depth3_points_shutdown with the pipeline
 * in it. The buffers in its list are BORROWED for the frame.
 *
 * Example (from depth3d_blend_gpu.c, in draw_all):
 *     depth3_points_draw(d, pass, cmd, vu, false);   // the sets under the quads and the volumes
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_points.h"
#include "render3d/depth3d_internal.h"   /* Depth3VertexUniforms: pushed again for the points' pipeline */

/* The block 'Points' of engine_points3d.vert (its second; std140, every
 * member a vec4). Filled by depth3_points_pack. */
typedef struct Depth3PointsUniforms {
    float right_ppu[4];      /* xyz: the camera's right (length 1), w: pixels a unit covers one unit ahead */
    float up_min[4];         /* xyz: the camera's up, w: the smallest radius drawn, pixels */
    float offset_scale[4];   /* xyz: the set's offset, w: its scale */
    float gain[4];           /* x: brightness, y: times the radius, z: the largest radius drawn (pixels), w: unused */
    Uint32 chunk[4];         /* uvec4: x points a chunk (0: no chunks), y its first row in the table, z its rows, w the set's 'first' */
    /* Read by engine_lines3d.vert only (a set of LINES; the spots' shader
     * declares the five rows above and never reads past them): */
    float screen[4];         /* x, y: half the picture's width and height, pixels; z, w unused */
    Uint32 strip[4];         /* uvec4: x points a run, y pieces a run, z 1 when closed, w the set's 'first' */
} Depth3PointsUniforms;
_Static_assert(sizeof(Depth3PointsUniforms) == 112, "engine_points3d.vert / engine_lines3d.vert, block Points: seven vec4s");

/* What the pass keeps for point sets. Private: depth3d.h only names the struct. */
struct Depth3PointsPass {
    SDL_GPUGraphicsPipeline *pipeline;   /* OWNED: spots added to the picture, depth-tested, not written */
    bool                     failed;     /* the pipeline could not be made (logged once): no point is drawn */
    SDL_GPUGraphicsPipeline *line_pipeline;   /* OWNED: the same for LINES, made by the first frame with a set of them */
    bool                     line_failed;     /* it could not be made (logged once): no line is drawn */
    bool                     ready;      /* this frame's blocks are packed and there is something to draw */
    Depth3Points             list[DEPTH3_MAX_POINT_SETS];     /* this frame's, as added */
    Uint32                   chunk_row[DEPTH3_MAX_POINT_SETS]; /* each one's first row in the table */
    Depth3PointsUniforms     block[DEPTH3_MAX_POINT_SETS];    /* each one's block, packed by depth3_points_prepare */
    /* THE CHUNK TABLE: this frame's offsets, all sets one after another;
     * 'chunk_used' of them. Written as vec4 rows (w 0) into 'chunk_transfer'
     * (OWNED) by depth3_points_prepare and copied to 'chunk_buffer' (OWNED;
     * both made by the first frame with a table) by
     * depth3_points_upload_chunks. */
    Vec3                     chunk_copy[DEPTH3_POINTS_MAX_CHUNKS];
    Uint32                   chunk_used;
    bool                     chunk_ready;   /* this frame's table is in the transfer buffer */
    SDL_GPUBuffer           *chunk_buffer;
    SDL_GPUTransferBuffer   *chunk_transfer;
};

/* A set's block for the shader, for a camera with the axes 'view' and the
 * horizontal field of view 'fov_x' drawing a picture 'width' x 'height'
 * pixels: the defaults put in (scale, size, the pixel limits), no negative
 * brightness, and for a set of LINES its runs. Pure. */
void depth3_points_pack(const Depth3Points *set, const Basis3 *view, float fov_x, Uint32 width, Uint32 height,
                        Depth3PointsUniforms *out);

/* The row of the frame's table that point 'k' of a chunked set (k from 0 at
 * its 'first') reads, its set's rows starting at 'row': what the vertex
 * shader works out. Pure. */
Uint32 depth3_points_chunk_row(const Depth3Points *set, Uint32 row, Uint32 k);

/* A new frame: no sets (depth3_begin). */
void depth3_points_begin_frame(Depth3 *d);

/* Before the frame's passes: makes the pipeline if this is the first frame
 * with a set, packs each set's block. True when points are to be drawn this
 * frame (the blended sub-pass must then run, depth3d_blend_gpu.c). */
bool depth3_points_prepare(Depth3 *d, const Depth3Scene *scene);

/* Records the copy of the frame's chunk table into its GPU buffer on the
 * frame's copy pass (depth3d.c, upload_frame); nothing when no set has one. */
void depth3_points_upload_chunks(Depth3 *d, SDL_GPUCopyPass *copy);

/* True when this frame has a chunk table to copy (the copy pass must run). */
bool depth3_points_chunks_pending(const Depth3 *d);

/* Draws the frame's sets whose 'over' is 'over', inside the blended
 * sub-pass's render pass. Binds its own pipeline: the caller binds the
 * quads' again before drawing quads. 'vu': the main pass's vertex block. */
void depth3_points_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu, bool over);

/* Releases the pipeline and frees the list (depth3_shutdown; safe if none,
 * and on a collecting Depth3, which has the list only). */
void depth3_points_shutdown(Depth3 *d);
