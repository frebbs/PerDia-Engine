/* =============================================================================
 * render3d/depth3d_field_internal.h: what the height field's files share with the pass
 *
 * PRIVATE to the lit pass: depth3d_field.c (the list, the buffers, the pure
 * sums, the block's packing), depth3d_field_gpu.c (the pipeline and the
 * draw) and depth3d.c (which calls the hooks below) include it, and the
 * field's test (for the block's packing); a game uses
 * render3d/depth3d_field.h only.
 *
 * OWNERSHIP: the struct is the Depth3's (d->field), allocated by the first
 * field a pass is given and freed by depth3_field_shutdown with the
 * pipeline in it. The buffers in its list are BORROWED for the frame.
 *
 * Example (from depth3d.c, main_pass):
 *     depth3_field_draw_lit(d, pass, cmd, vu, &uniforms);   // the height fields, with the opaque things
 * ============================================================================= */
#pragma once

#include "render3d/depth3d_field.h"
#include "render3d/depth3d_internal.h"   /* Depth3VertexUniforms, Depth3FragmentUniforms: pushed again for the field's pipeline */

/* The block 'Field' of engine_field3d.glsl (set 1 binding 1 in the vertex
 * shader, set 3 binding 1 in the fragment shader; std140, every member a
 * vec4). Filled by depth3_field_pack. */
typedef struct Depth3FieldUniforms {
    float grid[4];         /* x, y: the buffer's columns and rows; z, w: the first vertex drawn (i0, k0) */
    float window[4];       /* x, y: vertices drawn each way; z: the cell; w: the look (0 water, 1 map, 2 the screen) */
    float place[4];        /* x, y: world x, z of grid vertex (0, 0); z: the level; w: the height a unit of value */
    float lens[4];         /* x: the lift's limit (0: linear); y: the floor's depth; z: the refractive index; w: the gloss */
    float floor[4];        /* rgb: the floor; a: its lines' spacing (0: none) */
    float lines[4];        /* rgb: the lines; a: the caustics' real lift a unit of value (0: the drawn lift) */
    float wall[4];         /* rgb: the tank's sides */
    float absorb[4];       /* rgb: taken a unit of path */
    float body[4];         /* rgb: the water's own colour */
    float lamp[4];         /* xyz: the lamp; w: 1 with a lamp */
    float lamp_light[4];   /* rgb: its light on the water */
    float stops[4][4];     /* the map's four colours */
    float map[4];          /* x: full; y: glow */
    float screen[4];       /* x: the screen's gap below a glass floor (0: an opaque floor); y: its reach past the window;
                            * z: the frame's width */
} Depth3FieldUniforms;
_Static_assert(sizeof(Depth3FieldUniforms) == 17 * 16, "engine_field3d.glsl, block Field: 17 vec4s");
_Static_assert(offsetof(Depth3FieldUniforms, stops) == 11 * 16, "engine_field3d.glsl, block Field: f_stops");
_Static_assert(offsetof(Depth3FieldUniforms, map) == 15 * 16, "engine_field3d.glsl, block Field: f_map");

/* What the pass keeps for height fields. Private: depth3d.h only names the struct. */
struct Depth3FieldPass {
    SDL_GPUGraphicsPipeline *pipeline;   /* OWNED: opaque, depth-tested and written */
    bool                     failed;     /* the pipeline could not be made (logged once): no field is drawn */
    Depth3Field              list[DEPTH3_MAX_FIELDS];   /* this frame's, as added */
};

/* Whether 'f''s grid and window can be drawn: sides 2 .. DEPTH3_FIELD_MAX_SIDE,
 * the window inside the grid, a cell above 0. Pure. */
bool depth3_field_fits(const Depth3Field *f);

/* The block for 'f' (the defaults' guards put in: an index of refraction at
 * least 1, a 'full' above 0). Pure. */
void depth3_field_pack(const Depth3Field *f, Depth3FieldUniforms *out);

/* A new frame: no fields (depth3_begin). */
void depth3_field_begin_frame(Depth3 *d);

/* Makes the pipeline, once (the first field a pass with a GPU is given).
 * False when it could not (logged once; the fields are then not drawn). */
bool depth3_field_make_pipeline(Depth3 *d);

/* Draws the frame's fields inside the main pass (binds its own pipeline:
 * the caller binds its own again before drawing more). 'vu', 'fu': the main
 * pass's vertex and fragment blocks, pushed again for the field's shaders. */
void depth3_field_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                           const Depth3FragmentUniforms *fu);

/* Releases the pipeline and frees the list (depth3_shutdown; safe if none,
 * and on a collecting Depth3, which has the list only). */
void depth3_field_shutdown(Depth3 *d);
