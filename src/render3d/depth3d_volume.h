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
 *   - a GLOW volume is its own light: the sun, the lamps and the shadows do
 *     not light it (a glowing gas; a MEDIUM, below, is the lit kind), and
 *     no volume casts a shadow on the pass's solids. The fog between the
 *     eye and it dims it;
 *   - the extinction is one number for all colours (grey): what shows
 *     through a volume is dimmed, not tinted (the blending has one alpha).
 *   - the scene's depth behind each pixel comes from the opaque picture
 *     resolved to one sample, so the edge of a solid in front of a volume
 *     is not antialiased against the volume.
 *
 * A COLOUR RAMP (Depth3Volume.ramp, a "transfer function"). With
 * ramp.count >= 2 the texel's r is read as ONE NUMBER (a density, a
 * wavefunction with its sign, an action density) and the ramp turns it
 * into the texel the kind reads: the stops' rgb and a, blended between the
 * two stops round the number, the first stop's below them all, the last
 * one's above. Then brightness and density scale them as usual. A
 * compute shader writing one number a texel and a ramp chosen by the game
 * keep the field and its look apart. (A surface ignores the ramp.)
 *
 * A LIT MEDIUM (Depth3Volume.kind = DEPTH3_VOLUME_MEDIUM): fog, mist, the
 * water of a drop, smoke. Each texel's a is the EXTINCTION sigma_t (per
 * unit of length, as above) and its rgb the SINGLE-SCATTERING ALBEDO
 * (0..1 each: the share of what is taken out of a ray that is scattered
 * rather than absorbed; scattering sigma_s = albedo x sigma_t). It gives off
 * no light of its own: it scatters the light that reaches it, once
 * ("single scattering"), towards the eye:
 *     L = integral over the ray of  T(eye, x) sigma_s(x) S(x) dx
 *     S(x) = sum over lights of  p(cos theta) E_light T_light(x)  +  ambient
 *     T(a, b) = exp(-integral of sigma_t from a to b)        (Beer-Lambert)
 * where p is the HENYEY-GREENSTEIN phase function (phase_g: -1 back, 0 the
 * same every way, +1 forward; its integral over the sphere is exactly 1, so
 * scattering moves light and never makes it), theta the angle between the
 * light's way and the way to the eye, T_light what is left of the light
 * after the medium between it and x: the medium's own shadow. The SUN is
 * the scene's (its irradiance is PI x Depth3Scene.sun: the engine's colours
 * are what a white face square to a light shows), and shadowed by the
 * pass's solids too (its shadow map, read at each step: LIGHT SHAFTS
 * through a window, a tree's shadow in morning mist). Up to
 * DEPTH3_VOLUME_MAX_LAMPS point LAMPS (Depth3VolumeLamp, irradiance PI x
 * colour / distance^2) light it as well, shadowed by the medium only. The
 * AMBIENT term is the scene's ambient light scattered (a sky the same
 * every way: its in-scattered light is sigma_s x ambient, whatever the phase).
 * Each step's sum is taken exactly for a stretch of even stuff:
 *     T_step = exp(-sigma_t len),  light += T x sigma_s S (1 - T_step) / sigma_t.
 * THE LIGHT'S SHADOW is not marched again for every step of every pixel:
 * once a frame a compute shader fills a small LIGHT TEXTURE over the box
 * (light_side texels a side, OWNED by the pass): in each texel what is left
 * of the sun (r) and of each lamp (g, b, a) after the medium in the box
 * between them, from DEPTH3_VOLUME_LIGHT_STEPS steps; the march reads it
 * blended. depth3_volume_reference is the same sums on the CPU, the law the
 * tests check against closed forms. On purpose: light scattered more than
 * once is left out (a thick white cloud looks darker than one in the sky:
 * 'brightness' is the knob), and the medium's shadow on the pass's solids
 * is not cast.
 *
 * RESOLUTION (Depth3Volume.scale). 1 (or 0): every pixel is marched, in the
 * blended sub-pass. 2 or 4: a compute shader marches one pixel in 2 x 2 or
 * 4 x 4 into a texture of the pass's (before the blended sub-pass begins),
 * and the box is then drawn with an UPSAMPLE: each pixel blends the four
 * nearest marched ones, each counted by how near its depth is to the
 * pixel's own, so a solid's edge keeps the volume's edge sharp. The marched
 * pixels alternate between the nearest and the farthest depth of their
 * block (a checkerboard), so both sides of an edge have samples. A haze
 * marched at a quarter of the pixels costs about a quarter.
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
    DEPTH3_VOLUME_RAMP_STOPS = 8,         /* stops a colour ramp holds at most */
    DEPTH3_VOLUME_MAX_LAMPS = 3,          /* point lamps a medium is lit by at most */
    DEPTH3_VOLUME_LIGHT_SIDE_DEFAULT = 48,/* texels a side of a medium's light texture when light_side is 0 */
    DEPTH3_VOLUME_LIGHT_SIDE_MAX = 128,
    DEPTH3_VOLUME_LIGHT_STEPS = 32,       /* steps from a light texel to the box's side (or the lamp) */
};

/* What a volume's texels are (Depth3Volume.kind). */
typedef enum Depth3VolumeKind {
    DEPTH3_VOLUME_GLOW = 0,     /* rgb the light given off, a the extinction: its own light (the default) */
    DEPTH3_VOLUME_MEDIUM = 1,   /* rgb the scattering albedo 0..1, a the extinction: lit by the sun and lamps */
} Depth3VolumeKind;

/* A colour ramp: the texel's r through 'count' stops (2..DEPTH3_VOLUME_RAMP_STOPS;
 * 0: no ramp, the texel as it is). 'at' must rise from stop to stop. */
typedef struct Depth3VolumeRamp {
    int   count;
    float at[DEPTH3_VOLUME_RAMP_STOPS];      /* the number each stop stands at */
    Color color[DEPTH3_VOLUME_RAMP_STOPS];   /* rgb: the light (GLOW) or the albedo (MEDIUM); a: the extinction */
} Depth3VolumeRamp;

/* A point lamp lighting a medium. Its irradiance at a distance r is
 * PI x colour / r^2 (a white face square to it 1 unit away shows 'colour'),
 * kept finite inside 'radius'. */
typedef struct Depth3VolumeLamp {
    Vec3  at;       /* in the world */
    Color color;    /* rgb (0: no lamp) */
    float radius;   /* the lamp's size: nearer than this the light stops growing (> 0; 0: 0.05) */
} Depth3VolumeLamp;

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
    /* What the texels are, and how a MEDIUM is lit (see "A LIT MEDIUM"). */
    Depth3VolumeKind kind;
    Depth3VolumeRamp ramp;          /* a colour ramp for a one-number field (count 0: none) */
    float            phase_g;       /* MEDIUM: Henyey-Greenstein's g, kept within -0.95..0.95 */
    float            sun;           /* MEDIUM: times the scene's sun (0: the sun does not light it) */
    float            ambient;       /* MEDIUM: times the scene's ambient light */
    bool             no_shafts;     /* MEDIUM: the pass's solids cast no shadow into it (cheaper) */
    Depth3VolumeLamp lamps[DEPTH3_VOLUME_MAX_LAMPS];
    int              light_side;    /* MEDIUM: texels a side of its light texture (0: DEPTH3_VOLUME_LIGHT_SIDE_DEFAULT) */
    int              scale;         /* pixels a side marched as one: 1 (or 0) every pixel, 2, or 4 (a surface: 1) */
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

/* ---- The optics, on the CPU (pure: the tests check them against closed
 * forms; engine_volume3d_march.glsl does the same sums on the GPU) --------- */

/* The Henyey-Greenstein phase function, per steradian:
 *     p(cos theta) = (1 - g^2) / (4 PI (1 + g^2 - 2 g cos theta)^(3/2))
 * 'cos_theta' between the light's way and the scattered light's way, 'g'
 * kept within -0.95..0.95. Its integral over the sphere is 1, its mean
 * cosine g; g = 0 is 1 / (4 PI) every way. */
float depth3_volume_phase(float cos_theta, float g);

/* The ramp at 'value' into 'out' (rgba): blended between the two stops
 * round it, the first stop's below them all, the last's above. A ramp of
 * fewer than 2 stops gives (value, value, value, value). */
void depth3_volume_ramp_at(const Depth3VolumeRamp *ramp, float value, float out[4]);

/* The scene's light, as the reference march reads it (Depth3Scene's fields
 * of the same names: the direction TOWARDS the sun, any length but 0). */
typedef struct Depth3VolumeSky {
    Vec3  sun_dir;
    Color sun;
    Color ambient;
} Depth3VolumeSky;

/* A volume's texture on the CPU: the texel at the point 'cube' of the
 * box's cube -1..1 (as the GPU's blended read would give it), into 'out'
 * (rgba). 'user' is passed through. */
typedef void (*Depth3VolumeTexelFn)(Vec3 cube, void *user, float out[4]);

/* What a ray sees through a volume: the light that reaches the eye along it
 * (premultiplied, before the scene's fog) and the share of what is behind
 * the box still showing (the transmittance, 0..1). */
typedef struct Depth3VolumeSeen {
    Vec3  light;
    float through;
} Depth3VolumeSeen;

/* THE REFERENCE MARCH: what the GPU's march gives for the ray from 'eye'
 * along 'dir' (any length but 0) through volume 'v' (its kind, ramp,
 * brightness, density, steps, phase, sun, ambient and lamps) with texels
 * from 'texel', lit by 'sky', nothing else in the way (no solid, no fog),
 * each step read 'jitter' (0..1) of the way along it. A MEDIUM's light
 * shadow is marched for each step directly, DEPTH3_VOLUME_LIGHT_STEPS steps
 * to the box's side or the lamp (the GPU reads it from the light texture,
 * which holds the same sums at the texels). A surface (v->surface > 0) is
 * not marched here: both 0. */
Depth3VolumeSeen depth3_volume_reference(const Depth3Volume *v, Depth3VolumeTexelFn texel, void *user,
                                         const Depth3VolumeSky *sky, Vec3 eye, Vec3 dir, float jitter);

/* What is left of light crossing the box from the cube point 'from' along
 * the cube direction 'way' (the world way as depth3_volume_hit's 's') for
 * at most 'reach' world units, or to the box's side if that is nearer:
 * exp(-optical depth) from 'steps' midpoint steps. The light texture's
 * sums. */
float depth3_volume_light_through(const Depth3Volume *v, Depth3VolumeTexelFn texel, void *user, Vec3 from, Vec3 way,
                                  float reach, int steps);
