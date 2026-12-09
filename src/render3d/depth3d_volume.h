/* =============================================================================
 * render3d/depth3d_volume.h: glowing, see-through VOLUMES inside the lit 3D pass
 *
 * WHAT. A volume is a box in the world (a centre, three axes, three half
 * sizes) filled by a 3D TEXTURE: a cube of texels, each saying how much
 * light that bit of space gives off and how much it hides what is behind
 * it. A cloud of glowing gas, a field read from a simulation, a fog bank
 * of one room. The pass draws it inside the lit picture (render3d/depth3d.h):
 * a solid in front of the cloud hides it, a solid INSIDE it cuts it off
 * where it stands, the eye may fly into it, and the bloom and the tone
 * mapping apply to its light as to everything else.
 *
 * HOW: RAY MARCHING. For each pixel the box covers, the shader follows the
 * ray from the eye through that pixel, from where it enters the box to
 * where it leaves it (or meets the first solid, read from the scene's
 * depth, whichever is nearer), in even steps. At each step it reads the
 * texture (blended between its eight nearest texels) and adds the light
 * given off there, dimmed by everything already passed in front of it:
 * "emission and absorption", front to back. Once almost nothing behind
 * could still show (the stretch in front hides 99.6 %), it stops early.
 * Each pixel starts its walk a different fraction of a step in (a fixed
 * dither), so the steps do not show as rings ("banding"): they become a
 * fine even grain instead.
 *
 * THE TEXTURE belongs to the caller (BORROWED here): a 3D texture in
 * DEPTH3_VOLUME_FORMAT, four half floats a texel (made by
 * depth3_volume_texture_create, filled by depth3_volume_upload or, later,
 * by the caller's own compute shader: it may be written as storage). In
 * each texel: rgb is the light given off per unit of length (per metre in
 * a world in metres), a is the EXTINCTION per unit of length: how quickly
 * the stuff hides what is behind it (0: none, light shines through; 1: a
 * metre of it lets through e^-1, about 37 %). The texture's x runs along
 * the box's first axis (Basis3.right), y along the second (up), z along
 * the third (forward); texel (0, 0, 0) is at the box's corner -right, -up,
 * -forward. Between texels the GPU blends (linear filtering).
 *
 * A SURFACE (Depth3Volume.surface > 0). The same texture may be drawn as a
 * SOLID instead: the march stops at the first point where the texel's a
 * (times 'density') reaches the level 'surface', the "isosurface" of the
 * field (the skin of an orbital, of a star, of a drop), found between two
 * steps by halving the stretch five times. There the texel's rgb (times
 * 'brightness') is the surface's own COLOUR (its albedo, not a light), its
 * NORMAL is the way the field falls off fastest (the gradient, from six
 * more texels), and it is LIT as the pass's solids are: by the sun (with
 * the surface's own shadow on itself, from a short march towards the sun
 * through the same field: a lobe shades the lobe behind it), by the
 * ambient light, by the scene's highlight and studio (surface_shine,
 * surface_gloss; Depth3Scene.reflect_studio, highlight_max). On purpose: it
 * is still drawn in the blended sub-pass and writes no depth, so it takes
 * no shadow from the pass's solids and casts none on them, the lamps do
 * not light it, and things blended are sorted against it by its box's
 * centre. A field should fall off smoothly through the level (a few texels
 * wide), or the surface shows the texels as steps.
 *
 * WHEN. Between depth3_begin and depth3_end, one call per volume, at most
 * DEPTH3_MAX_VOLUMES a frame. The pass draws them after everything opaque,
 * blended over the picture in the same second pass as the blended quads
 * (render3d/depth3d_blend.h): the volumes and the quads are drawn far to
 * near by their centres, so a puff of smoke in front of a cloud covers it
 * and one behind it is covered.
 *
 * On purpose:
 *   - the box's axes are taken to be square to each other (a turn, as
 *     Basis3 is everywhere); each is made length 1 first. A slanted box is
 *     not a box this draws;
 *   - two volumes that overlap are each drawn whole, the farther first: the
 *     nearer then covers the farther, it is not mixed into it texel by
 *     texel;
 *   - the volume is its own light: the sun, the lamps and the shadows do
 *     not light it (a glowing gas, not smoke; smoke is a blended puff), and
 *     it casts no shadow. The fog between the eye and it dims it;
 *   - the scene's depth behind each pixel comes from the opaque picture
 *     resolved to one sample, so the edge of a solid in front of a volume
 *     is not antialiased against the volume.
 *
 * OWNERSHIP: depth3_volume copies the Depth3Volume (the caller's may go),
 * but its texture is BORROWED: it must live until the frame is drawn
 * (depth3_end has recorded it; release it only after the device has
 * finished, as any texture: at shutdown, or after SDL_WaitForGPUIdle). The
 * pass's own pipeline and sampler for volumes are OWNED by the Depth3,
 * made by the first frame with a volume, released by depth3_shutdown.
 *
 * Example (from labs/game/lab_volume.c):
 *     g_cloud = depth3_volume_texture_create(d, SIDE, SIDE, SIDE);    // once
 *     depth3_volume_upload(d, g_cloud, SIDE, SIDE, SIDE, rgba);        // SIDE^3 x 4 floats
 *     // ... each frame, between depth3_begin and depth3_end:
 *     const Depth3Volume v = {
 *         .centre = vec3(0.0f, 2.0f, 0.0f), .axes = basis3_from_yaw_pitch_roll(turn, 0.0f, 0.0f),
 *         .half = vec3(1.5f, 1.5f, 1.5f), .texture = g_cloud, .brightness = 2.0f, .density = 1.0f,
 *     };
 *     depth3_volume(d, &v);
 *     depth3_end(d, r, &scene);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/orient3d.h"   /* Basis3 */

/* The texture format a volume is read in: four 16-bit floats a texel (8 bytes). */
#define DEPTH3_VOLUME_FORMAT SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT

enum {
    DEPTH3_MAX_VOLUMES = 8,               /* volumes a frame; more are refused (counted in Depth3.volume_dropped) */
    DEPTH3_VOLUME_STEPS_DEFAULT = 128,    /* steps through the box's longest chord when Depth3Volume.steps is 0 */
    DEPTH3_VOLUME_STEPS_MIN = 8,
    DEPTH3_VOLUME_STEPS_MAX = 512,        /* the shader's limit: steps are kept between MIN and this */
    DEPTH3_VOLUME_TEXEL_BYTES = 8,        /* bytes a texel of DEPTH3_VOLUME_FORMAT */
    DEPTH3_VOLUME_MAX_SIDE = 2048,        /* texels a side SDL_GPU guarantees for a 3D texture */
};

/* One volume for one frame: a box and what fills it. Zero it, then set
 * what is needed: a zero brightness draws nothing worth seeing, a zero
 * density lets everything behind show through. */
typedef struct Depth3Volume {
    Vec3            centre;       /* the box's middle, in the world */
    Basis3          axes;         /* its three axes: the texture's x along right, y along up, z along forward */
    Vec3            half;         /* half its size along each axis (right, up, forward), > 0 */
    SDL_GPUTexture *texture;      /* BORROWED: 3D, DEPTH3_VOLUME_FORMAT; NULL draws nothing */
    float           brightness;   /* times each texel's rgb (the light given off) */
    float           density;      /* times each texel's a (the extinction) */
    int             steps;        /* steps through the box's longest chord (0: DEPTH3_VOLUME_STEPS_DEFAULT) */
    /* A SURFACE instead of a haze (see "A SURFACE" above). 0: the haze. */
    float           surface;        /* the level: the surface stands where a x density reaches this (> 0) */
    float           surface_shine;  /* 0..1: how much of it is a mirror (as depth3_material_shine) */
    float           surface_gloss;  /* 0..1: satin to polished */
} Depth3Volume;

/* Adds a volume to this frame (a copy; its texture is borrowed until the
 * frame is drawn). Between depth3_begin and depth3_end; also on a
 * collecting pass (depth3_begin_collect), which keeps the list for a
 * test. False when it was not added: outside a frame, the frame's list
 * full (both counted in d->volume_dropped), or a box with no size (not
 * counted: nothing to see). */
bool depth3_volume(Depth3 *d, const Depth3Volume *v);

/* This frame's volumes as added (d->volume_count of them), or NULL if none. */
const Depth3Volume *depth3_volumes(const Depth3 *d);

/* A 3D texture for a volume, 'w' x 'h' x 'depth' texels (each 1 to
 * DEPTH3_VOLUME_MAX_SIDE), in DEPTH3_VOLUME_FORMAT, made on d's device:
 * read by the volume shader (SAMPLER) and, where the GPU allows it,
 * writable by a compute shader (COMPUTE_STORAGE_WRITE). Its texels are
 * undefined until filled. OWNED by the caller: release it with
 * depth3_volume_texture_release before the pass is shut down. NULL
 * (logged) on failure or with no GPU. */
SDL_GPUTexture *depth3_volume_texture_create(Depth3 *d, Uint32 w, Uint32 h, Uint32 depth);

/* Releases a texture made by depth3_volume_texture_create (safe on NULL). */
void depth3_volume_texture_release(Depth3 *d, SDL_GPUTexture *texture);

/* Fills the whole texture from 'rgba': w x h x depth texels of four floats
 * each (rgb light, a extinction), x fastest, then y, then z (the texel at
 * x, y, z is rgba[4 * (x + w * (y + h * z))]). The floats become half
 * floats (kept within +-65504; NaN becomes 0). Copied at once, in slabs of
 * whole z slices through the pass's kept transfer buffer (render/gpu_staging.h),
 * each slab its own command buffer, submitted now: frames submitted after
 * it see the new texels. The sizes must be the texture's own. False
 * (logged) on failure or with no GPU. */
bool depth3_volume_upload(Depth3 *d, SDL_GPUTexture *texture, Uint32 w, Uint32 h, Uint32 depth, const float *rgba);

/* ---- Pure pieces (the tests check them; the shader mirrors the first) ------- */

/* Where the ray from 'eye' along 'dir' (any length but 0) is inside the
 * box: '*t0' where it enters (0 when the eye is inside), '*t1' where it
 * leaves, both in lengths of 'dir'. False (both 0) when it misses the box
 * or the box is wholly behind the eye. */
bool depth3_volume_hit(const Depth3Volume *v, Vec3 eye, Vec3 dir, float *t0, float *t1);

/* A float as a 16-bit "half" float (IEEE 754 binary16), rounded to the
 * nearest; beyond +-65504 kept at +-65504, NaN as 0. */
Uint16 depth3_volume_half(float f);

/* Bytes a w x h x depth volume texture takes (8 a texel), in 64 bits: a
 * large one passes 4 GB. */
Uint64 depth3_volume_bytes(Uint32 w, Uint32 h, Uint32 depth);

/* How many z slices of a w x h texture one upload slab carries: as many as
 * fit in GPU_STAGING_KEEP_MAX bytes, at least 1, at most 'depth'. 0 when
 * any size is 0. */
Uint32 depth3_volume_slab(Uint32 w, Uint32 h, Uint32 depth);
