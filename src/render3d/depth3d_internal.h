/* =============================================================================
 * render3d/depth3d_internal.h: what the lit pass's own files share
 *
 * PRIVATE to the 3D pass: depth3d.c, depth3d_shadow.c, depth3d_mesh.c, depth3d_model.c,
 * depth3d_surface.c, depth3d_lights.c, depth3d_terrain_gpu.c, depth3d_water_gpu.c and the blended
 * sub-pass's files (through depth3d_blend_internal.h) include it; a game uses
 * depth3d.h, depth3d_mesh.h, depth3d_terrain.h and depth3d_water.h only. It holds the shaders' uniform blocks (one C struct
 * each, member for member), the pipeline makers every kind of geometry
 * shares (the same lighting, depth test and multisampling; only the vertex
 * shader and its inputs differ), a helper that copies bytes into a GPU
 * buffer once, and the hooks depth3_end calls for the geometry kept on the
 * GPU (retained meshes and the ground).
 *
 * OWNERSHIP: every pipeline made here is the caller's (the Depth3 keeps it
 * and releases it in depth3_shutdown); 'd' is borrowed for each call.
 *
 * Example (from depth3d_mesh.c):
 *     d->mesh_pipeline = depth3_make_lit_pipeline(d, "engine_depth3d_mesh.vert.spv", 0, 1, &input);
 *     // ... and in depth3_end, inside the main pass:
 *     depth3_mesh_draw_lit(d, pass, cmd, &vu, &fu);
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_mesh.h"   /* Depth3Mesh, for depth3_mesh_order */

#include <stddef.h>   /* offsetof */

/* STD140, AND WHY IT IS CHECKED HERE. A GLSL 'uniform' block is laid out by
 * the "std140" rules: a vec4 or mat4 column starts on a 16-byte boundary, a
 * vec3 takes 16 bytes when a vec4 follows it, each element of an array takes
 * 16 bytes, and the block's size is a multiple of 16. The C structs below are
 * copied into those blocks byte for byte (SDL_PushGPU...UniformData), so each
 * member must sit exactly where the shader expects it. Nothing checks that at
 * run time: a member out of place only gives wrong pixels (on Metal most of
 * all). So _Static_assert checks it when the code COMPILES: sizeof gives the
 * struct's size in bytes, offsetof(Type, member) a member's distance from the
 * struct's start; a wrong number stops the build with the message given. */

/* The vertex shaders' uniform block (engine_depth3d*.vert, slot 0), in the
 * std140 way: every member a whole number of vec4s. */
typedef struct Depth3VertexUniforms {
    float view_projection[16];   /* the camera: world to clip space */
    float sun_matrix[DEPTH3_SHADOW_CASCADES][16];   /* the sun: world to each shadow map (depth3_shadow_matrix) */
    float shadow_bias[4];        /* x, y: metres out along the normal before the near, far shadow test */
    /* A PLANET'S AIR (depth3d_air.h), for each vertex's walk (engine_air3d_walk.glsl): the
     * fragment block's rows of the same names, copied (depth3_air_vertex_uniforms). */
    float eye_time[4];
    float sun_dir[4];
    float sun_color[4];
    float air_centre[4];
    float air_shell[4];
    float air_scatter[4];
    float air_mix[4];
} Depth3VertexUniforms;
/* The block 'Uniforms' (set 1, binding 0) of engine_depth3d.vert, engine_depth3d_mesh.vert,
 * engine_depth3d_terrain.vert and engine_depth3d_model.vert: 3 mat4 and 8 vec4 = 20 rows of 16 bytes
 * (engine_depth3d_water.vert and engine_depth3d_blend.vert declare the first 13 rows only: what
 * follows is pushed and not read). */
_Static_assert(sizeof(Depth3VertexUniforms) == 320, "engine_depth3d*.vert, block Uniforms: 320 bytes");
_Static_assert(offsetof(Depth3VertexUniforms, eye_time) == 208, "engine_depth3d*.vert, block Uniforms: eye_time");
_Static_assert(offsetof(Depth3VertexUniforms, air_mix) == 304, "engine_depth3d*.vert, block Uniforms: air_mix");
_Static_assert(offsetof(Depth3VertexUniforms, view_projection) == 0, "engine_depth3d*.vert, block Uniforms: view_projection");
_Static_assert(offsetof(Depth3VertexUniforms, sun_matrix) == 64, "engine_depth3d*.vert, block Uniforms: sun_matrix[2]");
_Static_assert(offsetof(Depth3VertexUniforms, shadow_bias) == 192, "engine_depth3d*.vert, block Uniforms: shadow_bias");

/* The rows of the cloud deck at the block's end (clouds_shape .. clouds_axis_z). */
enum { DEPTH3_CLOUD_ROWS = 8 };

/* The fragment shader's uniform block (engine_depth3d.frag), member for member
 * (std140: every member a vec4, so a C array of floats matches it with no
 * padding rules). */
typedef struct Depth3FragmentUniforms {
    float eye_time[4];
    float fog[4];
    float sun_dir[4];
    float sun_color[4];
    float ambient[4];
    float sky_up[4];
    float planet[4];
    float planet_color[4];
    float sky[4];
    float shadow[4];   /* x: one texel of the shadow map (uv), y: the shadow's strength (0: none), z: 1 in a frame with
                        * blended quads (depth3d_blend.h): every opaque pixel then writes its depth into the picture's alpha */
    float air[4];      /* x: cloud speed, y: cloud cover, z: the fog's falloff with height, w: sun scatter */
    float detail[4];   /* x: all details' strength, y: their relief (bump), z: specular anti-aliasing (Depth3Scene.specular_aa), w: the highlight's ceiling (highlight_max) */
    float detail_scale[DEPTH3_MAX_DETAILS / 4][4];   /* repeats per metre of detail 1, 2...; -1: no picture (skip) */
    /* The look (Depth3Look), packed four to a row: */
    float look_panel[4];   /* x, y: a panel; z, w: its ribs */
    float look_plate[4];   /* x: a floor plate, y: the grating, z: the glass frame, w: stripes a metre */
    float look_hull[4];    /* x, y: a hull plate; z, w: the band's low and high */
    float look_band[4];    /* rgb: the hull's band */
    float look_stripe[4];  /* rgb: the dark stripes */
    float look_space[4];   /* rgb: space, a: the stars' share */
    float look_stars[4];   /* rgb: the stars, a: their brightness */
    float look_nebula[4];  /* rgb: the nebula's first colour, a: how much of the sky it covers */
    float look_ring[4];    /* xyz: the rings' axis, w: the gap */
    float look_ring2[4];   /* x, y: inner and outer radius */
    float look_galaxy[4];      /* rgb: the galaxy band, a: its width */
    float look_galaxy_axis[4]; /* xyz: its plane's pole, w: its dust lanes */
    float look_galaxy_core[4]; /* xyz: the way to its core, w: the stars' colour spread */
    float look_nebula2[4];     /* rgb: the nebula's second colour */
    float look_sun[4];         /* x: the disc's angular radius, y: its glare, z: its brightness */
    float look_cloud[4];   /* x: height, y: scale, z, w: the wind's way */
    float look_cloud2[4];  /* x: the cloud shadow's strength */
    /* MANY LIGHTS (depth3d_lights.c): the clusters' shape; the lights are in storage buffers. */
    float light_grid[4];    /* x, y: pixels a tile across and down; z: slices per natural log of distance; w: lights shaded */
    float light_depth[4];   /* x: the near plane (a pixel's depth to its distance), y: the first slice's far end,
                             * z: 1 when lamps cast this frame (depth3d_lamp_shadow.h), w: one texel of their atlas (uv) */
    /* THE GROUND (depth3d_terrain.h), for its draws only: x the flat material
     * code, y the steep one, z the normal's height (y) below which the ground
     * is steep, w the width of the dithered band between them. */
    float terrain[4];
    /* THE BLACK HOLE (Depth3BlackHole; engine_blackhole3d.glsl): */
    float hole[4];         /* xyz: towards it, w: the shadow's angular radius (0: none) */
    float hole_disc[4];    /* xyz: the disc's axis, w: its outer radius in M (0: no disc) */
    float hole_frame[4];   /* x: the observer's distance (M), y: the clock (M / c), z: brightness, w: hottest temperature (K) */
    float reflect_info[4]; /* REFLECTIONS (depth3d_reflect.c): x 1 if the sky's cube is there, y its last mip level, z the strength, w the studio's (reflect_studio) */
    /* THE WORMHOLE (Depth3Wormhole; engine_wormhole3d.glsl): */
    float worm[4];         /* xyz: towards it, w: the sphere's angular radius (0: none) */
    float worm_glow[4];    /* rgb: the glow, a: its width (radians) */
    float worm_far[4];     /* rgb: the far galaxy's band, a: its half thickness */
    float worm_far_axis[4];   /* xyz: the pole of its plane, w: its stars' brightness */
    float worm_far_core[4];   /* xyz: the way to its core (square to the pole), w: unused */
    float worm_nebula[4];  /* rgb: the far nebulae's colour, a: how much they cover */
    /* A PLANET'S AIR (Depth3Air, depth3d_air.h; engine_air3d.glsl), all zero with none: */
    float air_centre[4];   /* xyz: the planet's centre, w: the ground's radius (0: no air) */
    float air_shell[4];    /* x: the air's top (a radius), y: Rayleigh's scale height, z: the haze's, w: the haze's g */
    float air_scatter[4];  /* rgb: Rayleigh scattering per metre at the ground, a: the haze's */
    float air_mix[4];      /* x: how much of the shell's look (depth3_air_space), y: brightness, z: the haze's dimming over its scattering */
    float worm_bend[WORMHOLE3_TABLE / 4][4];   /* the bending table (wormhole3_table), four to a row */
    /* A PLANET'S CLOUD DECK (Depth3Clouds, depth3d_clouds.h; engine_clouds3d.glsl), all zero with none: */
    float clouds_shape[4];   /* x: the cover 0..1, y: the deck's base (a radius), z: its top (a radius), w: density a metre */
    float clouds_noise[4];   /* x: noise cells across the planet's radius, y: a first cell (metres), z: the finest, w: the seed */
    float clouds_drift[4];   /* xyz: the wind's slide (noise cells), w: one pixel's angle (radians) */
    float clouds_light[4];   /* rgb: the sunlight on the clouds above the air, w: the shadow's strength */
    float clouds_sky[4];     /* x: the stars by night, y: the twilight's glow, z: 1 with a deck */
    float clouds_axis_x[4];  /* xyz: the planet's own x axis in the world */
    float clouds_axis_y[4];  /* ... its y */
    float clouds_axis_z[4];  /* ... its z */
    /* IRRADIANCE PROBES (depth3d_probes.h; engine_probe3d_read.glsl), all zero with none bound: */
    float probes[4];         /* x: the block's grids (0: none bound), y: its bias_share, z: the light's first row, w: the strength */
} Depth3FragmentUniforms;
/* The block 'Scene' (set 3, binding 0) of engine_depth3d.frag: 48 vec4 rows, the table's and the cloud deck's. A
 * helper macro writes one check per member: 'row' is the member's vec4 row
 * in the block (its offset over 16), '#member' turns the name into a string,
 * and the adjacent string literals join into one message. */
#define DEPTH3_SCENE_ROW(member, row) \
    _Static_assert(offsetof(Depth3FragmentUniforms, member) == (row) * 16, "engine_depth3d.frag, block Scene: " #member)
_Static_assert(sizeof(Depth3FragmentUniforms) == (48 + WORMHOLE3_TABLE / 4 + DEPTH3_CLOUD_ROWS + 1) * 16,
               "engine_depth3d.frag, block Scene: 1936 bytes");
DEPTH3_SCENE_ROW(eye_time, 0);          DEPTH3_SCENE_ROW(fog, 1);               DEPTH3_SCENE_ROW(sun_dir, 2);
DEPTH3_SCENE_ROW(sun_color, 3);         DEPTH3_SCENE_ROW(ambient, 4);           DEPTH3_SCENE_ROW(sky_up, 5);
DEPTH3_SCENE_ROW(planet, 6);            DEPTH3_SCENE_ROW(planet_color, 7);      DEPTH3_SCENE_ROW(sky, 8);
DEPTH3_SCENE_ROW(shadow, 9);            DEPTH3_SCENE_ROW(air, 10);              DEPTH3_SCENE_ROW(detail, 11);
DEPTH3_SCENE_ROW(detail_scale, 12);     DEPTH3_SCENE_ROW(look_panel, 14);       DEPTH3_SCENE_ROW(look_plate, 15);
DEPTH3_SCENE_ROW(look_hull, 16);        DEPTH3_SCENE_ROW(look_band, 17);        DEPTH3_SCENE_ROW(look_stripe, 18);
DEPTH3_SCENE_ROW(look_space, 19);       DEPTH3_SCENE_ROW(look_stars, 20);       DEPTH3_SCENE_ROW(look_nebula, 21);
DEPTH3_SCENE_ROW(look_ring, 22);        DEPTH3_SCENE_ROW(look_ring2, 23);       DEPTH3_SCENE_ROW(look_galaxy, 24);
DEPTH3_SCENE_ROW(look_galaxy_axis, 25); DEPTH3_SCENE_ROW(look_galaxy_core, 26); DEPTH3_SCENE_ROW(look_nebula2, 27);
DEPTH3_SCENE_ROW(look_sun, 28);         DEPTH3_SCENE_ROW(look_cloud, 29);       DEPTH3_SCENE_ROW(look_cloud2, 30);
DEPTH3_SCENE_ROW(light_grid, 31);       DEPTH3_SCENE_ROW(light_depth, 32);      DEPTH3_SCENE_ROW(terrain, 33);
DEPTH3_SCENE_ROW(hole, 34);             DEPTH3_SCENE_ROW(hole_disc, 35);        DEPTH3_SCENE_ROW(hole_frame, 36);
DEPTH3_SCENE_ROW(reflect_info, 37);
DEPTH3_SCENE_ROW(worm, 38);             DEPTH3_SCENE_ROW(worm_glow, 39);        DEPTH3_SCENE_ROW(worm_far, 40);
DEPTH3_SCENE_ROW(worm_far_axis, 41);    DEPTH3_SCENE_ROW(worm_far_core, 42);    DEPTH3_SCENE_ROW(worm_nebula, 43);
DEPTH3_SCENE_ROW(air_centre, 44);       DEPTH3_SCENE_ROW(air_shell, 45);        DEPTH3_SCENE_ROW(air_scatter, 46);
DEPTH3_SCENE_ROW(air_mix, 47);
DEPTH3_SCENE_ROW(worm_bend, 48);
/* The cloud deck's rows, after the bending table's 64 (depth3d_clouds.c). */
DEPTH3_SCENE_ROW(clouds_shape, 112);    DEPTH3_SCENE_ROW(clouds_noise, 113);    DEPTH3_SCENE_ROW(clouds_drift, 114);
DEPTH3_SCENE_ROW(clouds_light, 115);    DEPTH3_SCENE_ROW(clouds_sky, 116);      DEPTH3_SCENE_ROW(clouds_axis_x, 117);
DEPTH3_SCENE_ROW(clouds_axis_y, 118);   DEPTH3_SCENE_ROW(clouds_axis_z, 119);   DEPTH3_SCENE_ROW(probes, 120);
#undef DEPTH3_SCENE_ROW

/* What engine_depth3d.frag declares, the lit pass's pixel shader that every
 * kind of lit geometry shares: its samplers (shadow_map, detail_map,
 * sky_cube, surface_colour, surface_map, lamp_atlas), its storage buffers (Lamps,
 * Clusters, LampFaces, Probes) and its uniform blocks (Scene, Surfaces, Sea, Ground). A pipeline made
 * with FEWER than the shader reads has no place for the rest: on Vulkan the
 * shader then reads a descriptor that was never written, which can fault the
 * GPU (VK_ERROR_DEVICE_LOST). So every pipeline gets the shader from
 * depth3_load_lit_fragment, never from its own numbers;
 * tests/test_depth3d_sea.c reads the compiled shader and checks these. */
enum {
    DEPTH3_LIT_FRAGMENT_SAMPLERS = 6,   /* the sun's map, details, the sky's cube, two surface arrays, the lamps' atlas */
    DEPTH3_LIT_FRAGMENT_STORAGE  = 4,   /* the lamps, their clusters, the lamps' shadow records, the probes (depth3d_probes.h) */
    DEPTH3_LIT_FRAGMENT_BLOCKS   = 4,
};

/* Loads engine_depth3d.frag with the counts above (the caller releases it
 * once its pipeline is made). NULL (logged by shader_load_storage) on
 * failure. */
SDL_GPUShader *depth3_load_lit_fragment(Depth3 *d);

/* A pipeline of the main pass: 'vertex_shader' (a file in shaders/, with
 * that many vertex samplers and uniform blocks) feeding engine_depth3d.frag,
 * the inputs as 'input' says; triangle lists, no culling, reversed depth
 * tested and written, the pass's multisampling. NULL (logged) on failure. */
SDL_GPUGraphicsPipeline *depth3_make_lit_pipeline(Depth3 *d, const char *vertex_shader, Uint32 vertex_samplers,
                                                  Uint32 vertex_uniforms, const SDL_GPUVertexInputState *input);

/* A pipeline of the shadow pass: 'vertex_shader' feeding the empty
 * engine_shadow3d.frag, depth only into the shadow map's format, with the slope
 * bias the shadow map was made for. NULL (logged) on failure. */
SDL_GPUGraphicsPipeline *depth3_make_shadow_pipeline(Depth3 *d, const char *vertex_shader, Uint32 vertex_samplers,
                                                     Uint32 vertex_uniforms, const SDL_GPUVertexInputState *input,
                                                     float slope_bias);

/* The shadow map's size limits, texels a side of one cascade. */
enum { DEPTH3_SHADOW_MIN_TEXELS = 64, DEPTH3_SHADOW_MAX_TEXELS = 8192 };

/* The size the shadow map is MADE with for 'scene', texels a side of one
 * cascade: scene->shadow_map_size kept between the two limits above, or 0
 * when it is 0 or less (shadows off). Everything that depends on a texel's
 * size asks this, never the scene's field: the map, the texel the shaders
 * step by, the snapping in depth3_shadow_matrix and the culling's margin. */
Uint32 depth3_shadow_texels(const Depth3Scene *scene);

/* REFLECTIONS (depth3d_reflect.c). The pipeline that draws the sky box
 * into a face of the cube: the streamed vertices' pipeline with one sample
 * and no depth (depth3d.c). */
SDL_GPUGraphicsPipeline *depth3_make_sky_cube_pipeline(Depth3 *d);
/* Makes the cube's sampler and 1-texel stand-in (depth3_init). False on failure. */
bool depth3_reflect_init(Depth3 *d);
/* Releases everything of the reflections (depth3_shutdown). */
void depth3_reflect_release(Depth3 *d);
/* The texture to bind where the shader reads the cube: the cube, or the
 * stand-in while none is made or the cube is being drawn. */
SDL_GPUTexture *depth3_reflect_bound(const Depth3 *d);
/* Before the main pass, with the frame's uniforms 'u' filled and its
 * vertices on the GPU: clears the stand-in once; if the scene asks for a
 * cube and its sky changed, draws the sky into the cube and its mipmaps;
 * then fills u's reflect_info for the main pass. */
void depth3_reflect_bake(Depth3 *d, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene, Depth3FragmentUniforms *u);

/* ---- Textured surfaces (depth3d_surface.c) -------------------------------------- */

/* Makes the pass's surface set with its two 1-texel stand-in textures
 * (depth3_init; d->gpu must be set). False (logged) on failure. */
bool depth3_surface_init(Depth3 *d);
/* Releases the set and its textures (depth3_shutdown; safe if none). */
void depth3_surface_release(Depth3 *d);
/* The surfaces' two samplers into out[0] and out[1] (an array parameter is
 * a pointer: the caller's two entries are written), and the block
 * 'Surfaces' pushed as the fragment shader's second: depth3_bind_lit's. */
void depth3_surface_bind(Depth3 *d, SDL_GPUTextureSamplerBinding out[2], SDL_GPUCommandBuffer *cmd);
/* depth3_begin, on a pass with a GPU: a load begun by
 * depth3_load_surfaces_begin whose pictures are all ready is sent to the GPU
 * now (one frame pays the upload); otherwise nothing. */
void depth3_surface_poll(Depth3 *d);

/* Binds the main pass's fragment samplers (the shadow map, the detail
 * pictures, the sky's cube map, the surfaces' two arrays) and pushes the
 * uniform blocks (Uniforms, Scene, Surfaces): called
 * after each pipeline is bound, so every kind of geometry is lit the same. */
void depth3_bind_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3VertexUniforms *vu,
                     const Depth3FragmentUniforms *fu);

/* Copies 'bytes' from 'data' into 'buffer' at 'offset' (its own command
 * buffer, submitted at once) through the pass's kept transfer buffer
 * (d->staging: up to 1 MB makes no GPU object). 'cycle': as
 * gpu_staging_upload_buffer's (true for a buffer a frame may still be
 * drawing from). False (logged) if the GPU refused. */
bool depth3_upload_buffer(Depth3 *d, SDL_GPUBuffer *buffer, Uint32 offset, const void *data, Uint32 bytes, bool cycle);

/* THE LENS (depth3d_lens.c), after the lit picture is drawn on 'cmd'
 * (NULL: nothing recorded): an AUTO lens meters the picture on the GPU and
 * multiplies it by the adapted exposure there; a lens with its own glow
 * lays it on the picture (depth3d_glow.c); then the picture goes into the
 * 2D batch of 'r' as one sprite over the game area, tinted by a set
 * exposure, of RENDER_KIND_OWN_GLOW when the renderer's glow must leave it
 * out (Depth3Lens.glow NONE or LENS). The kind in force is put back after,
 * so 2D drawn next is drawn as it would have been. */
void depth3_lens_hand_over(Depth3 *d, Renderer *r, SDL_GPUCommandBuffer *cmd, const Depth3Lens *lens);
/* Releases the lens's GPU objects and its pass (d->lens). Safe with none. */
void depth3_lens_shutdown(Depth3 *d);

/* ---- Pattern spaces (depth3d_space.c) ------------------------------------------- */

/* A new frame: no run open, none kept. */
void depth3_space_begin_frame(Depth3 *d);
/* The frame's vertices are all there: the open run, if any, is ended. */
void depth3_space_end_frame(Depth3 *d);
/* Frees the list of runs (depth3_shutdown; safe if none). */
void depth3_space_shutdown(Depth3 *d);
/* Pushes the block 'Space' of engine_depth3d.vert as "placed by the world"
 * (before a draw of streamed vertices that has no run: the sky box). */
void depth3_space_push_world(SDL_GPUCommandBuffer *cmd);
/* Draws the frame's streamed vertices (the pipeline and the vertex buffer
 * bound, depth3_bind_lit done): each run after its own space, the plain
 * stretches between them after the world's. One draw when there is no run. */
void depth3_space_draw(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd);

/* ---- Natural ground's detail (depth3d_ground.c) --------------------------------- */

/* Works out this frame's block 'Ground' into d->ground.rows for 'scene'
 * (its eye and its look): depth3_end, once a frame. */
void depth3_ground_prepare(Depth3 *d, const Depth3Scene *scene);
/* Pushes the block 'Ground' as the fragment shader's fourth (depth3_bind_lit's). */
void depth3_ground_push(const Depth3 *d, SDL_GPUCommandBuffer *cmd);

/* ---- Culling (depth3d_cull.c) ------------------------------------------------- */

/* Works out this frame's culling into d->cull: the camera's frustum (the
 * main pass's matrix for d's picture), each shadow map's sides from
 * 'sun_matrices' (DEPTH3_SHADOW_CASCADES x 16 floats), the way shadows fall,
 * the benchmark's switches from 'r' (may be NULL); the counts zeroed. */
void depth3_cull_prepare(Depth3 *d, const Renderer *r, const Depth3Scene *scene, const float *sun_matrices);
/* The passes (bit 0 main, bit 1 + c shadow map c) a sphere or a box may be
 * drawn in; 'casts' false: the main pass at most. All of them (as far as
 * 'casts' allows) when culling is off. A casting sphere also gets
 * DEPTH3_CULL_LAMP_BIT when it meets a casting lamp's (depth3d_cull.h). */
Uint32 depth3_cull_sphere(const Depth3Cull *c, Vec3 centre, float radius, bool casts);
Uint32 depth3_cull_box(const Depth3Cull *c, Vec3 lo, Vec3 hi, bool casts);
/* False when a sphere is farther from the eye than 'max_distance' (0: no
 * limit) or spans fewer than 'min_pixels' (0: no limit) game pixels. */
bool depth3_cull_reach(const Depth3Cull *c, Vec3 centre, float radius, float max_distance, float min_pixels);

/* ---- Retained meshes (depth3d_mesh.c) ---------------------------------------- */

/* Sorts this frame's instances by mesh, culls them (d->cull: which passes
 * each may be drawn in) and copies each pass's to the GPU, one after
 * another (in the copy pass depth3_end has open). Nothing when there are none. */
void depth3_mesh_upload(Depth3 *d, SDL_GPUCopyPass *copy);
/* The casting instances into shadow map 'cascade' that can shadow the view
 * (inside the shadow pass, the cascade's viewport set; 'sun_matrix' its 16
 * floats). */
void depth3_mesh_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix,
                             int cascade);
/* Every instance the camera may see into the main pass, one instanced draw per mesh. */
void depth3_mesh_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                          const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu);
/* The order two meshes' runs of instances are drawn in: negative if 'a'
 * comes first, positive if 'b', 0 for the same mesh. By the number each
 * was given as it was made (Depth3Mesh.id), so the order is the same every
 * run of the program; never by where the structs happen to lie in memory. */
int depth3_mesh_order(const Depth3Mesh *a, const Depth3Mesh *b);
/* Makes the shadow pipeline for meshes if meshes are in use and it is not
 * made yet (called every frame by the shadow pass: meshes may come into use
 * after the map was made). If it cannot be made, that is logged and
 * remembered in d->mesh_shadow_failed: meshes then cast no shadows, and it
 * is not tried again until the shadow map is made anew. */
void depth3_mesh_shadow_init(Depth3 *d, float slope_bias);
/* Releases what depth3d_mesh.c made on the pass (safe if nothing). */
void depth3_mesh_shutdown(Depth3 *d);
/* The GPU-written runs (depth3d_mesh_gpu.c): which passes each is drawn in
 * (Depth3GpuRun.passes, from the frame's culling), and the runs of pass 'p'
 * drawn, one instanced draw each, with the mesh pipeline bound ('lit_cmd':
 * the lit pass's command buffer, to push each mesh's block; NULL in a shadow
 * pass). */
void depth3_mesh_gpu_cull(Depth3 *d);
void depth3_mesh_gpu_draw(const Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *lit_cmd, int p);

/* ---- The ground (depth3d_terrain_gpu.c) ---------------------------------------- */

/* The casting terrains into shadow map 'cascade' (inside the shadow pass,
 * the cascade's viewport set), round the scene's eye; rings and blocks no
 * shadow on the view can come from are left out. */
void depth3_terrain_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene,
                                const float *sun_matrix, int cascade);
/* Every terrain into the main pass, each with its own materials in a copy
 * of 'fu'; blocks out of the camera's view are left out. */
void depth3_terrain_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene,
                             const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu);
/* The same for terrains (d->terrain_shadow_failed: the ground then casts no shadows). */
void depth3_terrain_shadow_init(Depth3 *d, float slope_bias);
/* Releases what depth3d_terrain_gpu.c made on the pass (safe if nothing). */
void depth3_terrain_shutdown(Depth3 *d);

/* ---- Textured models (depth3d_model.c) ----------------------------------------- */

/* Which passes each of this frame's model copies is drawn in (d->cull),
 * and their counts added to the culling's: after depth3_cull_prepare and
 * the meshes' upload (which sets those counts). */
void depth3_model_prepare(Depth3 *d);
/* The casting copies into shadow map 'cascade' (inside the shadow pass, its viewport set). */
void depth3_model_draw_shadow(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const float *sun_matrix,
                              int cascade);
/* Every copy the camera may see into the main pass, one draw each. */
void depth3_model_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd,
                           const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu);
/* The same for models as depth3_mesh_shadow_init (logged once on failure: models then cast no shadows). */
void depth3_model_shadow_init(Depth3 *d, float slope_bias);
/* Releases the models' shadow pipeline with the shadow map it was made for (safe if none). */
void depth3_model_shadow_release(Depth3 *d);
/* Releases what depth3d_model.c made on the pass (safe if nothing). */
void depth3_model_shutdown(Depth3 *d);

/* ---- Many lights (depth3d_lights.c) -------------------------------------------- */

/* Makes the light lists (GPU buffers, CPU arrays): false (logged) on failure. */
bool depth3_lights_init(Depth3 *d);
/* Releases them (safe if none). */
void depth3_lights_shutdown(Depth3 *d);
/* A new frame: no lights added yet, the counts zeroed. */
void depth3_lights_begin(Depth3 *d);
/* Culls, picks and assigns this frame's lights (the scene's and the added
 * ones) and writes them into the transfer buffer: before the copy pass. */
void depth3_lights_prepare(Depth3 *d, const Depth3Scene *scene);
/* True when depth3_lights_prepare left lights to copy. */
bool depth3_lights_pending(const Depth3 *d);
/* Copies them to the GPU (inside the frame's copy pass). */
void depth3_lights_upload(Depth3 *d, SDL_GPUCopyPass *copy);
/* The light rows of the fragment uniforms. */
void depth3_lights_uniforms(const Depth3 *d, Depth3FragmentUniforms *u);
/* Binds the two storage buffers engine_depth3d.frag reads (with every lit pipeline). */
void depth3_lights_bind(const Depth3 *d, SDL_GPURenderPass *pass);

/* ---- Water (depth3d_water_gpu.c) ----------------------------------------------- */

/* This frame's waters into the main pass, blended, after everything else. */
void depth3_water_draw_lit(Depth3 *d, SDL_GPURenderPass *pass, SDL_GPUCommandBuffer *cmd, const Depth3Scene *scene,
                           const Depth3VertexUniforms *vu, const Depth3FragmentUniforms *fu);
/* Releases what depth3d_water_gpu.c made on the pass (safe if nothing). */
void depth3_water_shutdown(Depth3 *d);

/* A PLANET'S AIR (depth3d_air.c). The scene the pass draws, fitted to the
 * eye's height in the air: 'scene' itself when nothing changes, else
 * '*fitted' (written: a copy) with the sun's shadows off above the air's
 * shadow_height and the sky box pushed out beyond the planet's far side. */
const Depth3Scene *depth3_air_fit(const Depth3Scene *scene, Depth3Scene *fitted);

/* The air's rows of the block Scene (air_centre .. air_mix) from
 * scene->air; left zero with no air. */
void depth3_air_uniforms(const Depth3Scene *s, Depth3FragmentUniforms *u);

/* The vertex block's air rows (eye_time .. air_mix) copied from the
 * fragment block 'fu' (filled first: fill_uniforms in depth3d.c), so each
 * vertex walks the same air as the sky's pixels. */
void depth3_air_vertex_uniforms(const Depth3FragmentUniforms *fu, Depth3VertexUniforms *vu);

/* A PLANET'S CLOUD DECK (depth3d_clouds.c). The deck's rows of the block
 * Scene (clouds_shape .. clouds_axis_z) from scene->air.clouds, left zero
 * with no air or no deck; with one, the ground sky's own flat cloud layer
 * (the row 'air''s cover) is turned off. Called after depth3_air_uniforms. */
void depth3_clouds_uniforms(const Depth3Scene *s, Depth3FragmentUniforms *u);
