/* =============================================================================
 * render3d/depth3d.h: a depth-buffered, lit 3D pass beside the 2D batch
 *
 * OPTIONAL: a game that never calls depth3_init pays nothing (no GPU object,
 * no memory; its shaders are files on disk). halls/ is the worked example
 * (docs/guide/3d-lit-pass.md).
 *
 * WHY. The engine's renderer (render/renderer.h) draws 2D triangles in the
 * order they are given: a 3D scene must be sorted far to near (painter3d.h),
 * which goes wrong for rooms seen from inside, where long walls, floors and
 * small things overlap in depth. A DEPTH BUFFER fixes that for good: the GPU
 * keeps, for every pixel, how near the nearest thing drawn there is, and
 * draws a new pixel only if it is nearer. Then the order does not matter.
 *
 * HOW. Between renderer_begin_frame and renderer_end_frame (that is, in a
 * game's world_draw), the frame's command buffer (renderer_frame_commands)
 * is open and no render pass is running. Depth3 records its OWN passes on it, before the
 * renderer records its 2D pass at the end of the frame:
 *   1. a copy pass: this frame's 3D vertices to the GPU;
 *   2. a SHADOW pass: the same triangles, depth only, seen from the sun
 *      (depth3d_shadow.c): what the sun reaches;
 *   3. a render pass into an HDR colour texture with a depth texture (4x
 *      multisampling where the GPU has it, resolved into a texture the
 *      shaders can read), lit per pixel by engine_depth3d.frag, with faint DETAIL
 *      pictures over the surfaces (depth3d_detail.c: grime, grain, bark) and
 *      whole textured SURFACES where a face names one (depth3d_surface.h:
 *      colour, relief, shine and glow from pictures);
 *   4. only in a frame with BLENDED quads (depth3d_blend.h: smoke, fire,
 *      beams, glass) or VOLUMES (depth3d_volume.h: glowing clouds in a box,
 *      ray-marched through a 3D texture): a second render pass on the same
 *      targets, the quads and volumes sorted far to near, tested against
 *      the opaque depth and blended over the picture;
 * then it hands that colour texture to the 2D batch as ONE picture covering
 * the screen (renderer_sprite). So the engine's bloom and tone mapping still
 * apply to the 3D scene, and everything drawn after (the HUD) lies on top.
 *
 * THE LOOK: what the shaders draw inside a pattern, the starry sky, the
 * planet's rings and the clouds (sizes, colours, heights) is the game's
 * choice: a Depth3Look (depth3_look_default fills the engine's values;
 * depth3_set_look gives the game's own). The light and air of a scene (fog,
 * sun, sky colours, shadows, clouds' cover) come with each frame's Depth3Scene.
 *
 * COORDINATES: the world as render3d uses it (render3d/math3d.h): x east,
 * y up, z north, in the game's units (metres: the look's, the shadows' and the details'
 * sizes are given in them). The camera is
 * given by its eye, YAW (0: looking north, +z; a quarter turn: east) and
 * PITCH (radians DOWN from level), as View3 (render3d/view3d.h).
 *
 * WORLDS LARGER THAN FLOATS: the pass takes floats, good to about 7 digits
 * (a millimetre only within a few kilometres of zero). A world at planet
 * or orbit scale keeps its places in doubles (DVec3, render3d/dvec3.h),
 * chooses an ORIGIN each frame (usually the eye itself), and draws
 * everything at (place - origin) as floats: dvec3_relative(place, origin),
 * the difference taken in doubles first; Depth3Scene.eye is then
 * dvec3_relative(eye, origin), (0, 0, 0) when the origin is the eye. What
 * then stays exact: shading, shadows, lamps and the fog's distance (all
 * relative). What does not: a pattern placed by the WORLD position slides
 * over a surface as the origin moves (anchor its mesh:
 * depth3_mesh_set_anchored in render3d/depth3d_mesh.h); and the height fog
 * and the clouds read their height (y) from the origin, not from the
 * ground, so such a world sets them for the origin's height or leaves
 * them out.
 *
 * DEPTH: "reversed" and with no far plane (depth3_view_projection): the
 * depth stored is near / distance, 1 at the near plane falling towards 0
 * far away, compared with GREATER. With a floating-point depth texture this
 * keeps precision at every distance, so far walls never flicker through
 * each other ("z-fighting").
 *
 * OWNERSHIP AND LIFETIME: the Depth3 owns its GPU objects (made by
 * depth3_init, released by depth3_shutdown before the device goes); the
 * device is BORROWED. The vertex memory written between depth3_begin and
 * depth3_end is the GPU's mapped transfer buffer: valid only in between.
 * No allocation per frame: the buffers have fixed sizes (DEPTH3_MAX_VERTICES).
 *
 * TESTS: depth3_begin_collect makes a Depth3 with no GPU that writes its
 * vertices into the caller's array, as the renderer's collecting mode does,
 * so drawing code can be checked headless.
 *
 * USED BY halls/ (game/world_draw.c, game/scene_draw.c). The pattern: ONE
 * Depth3 for the run, owned by the game (a static is fine), made on the
 * first frame that has a GPU and released by the game's GPU shutdown hook;
 * each frame begin, add faces, end. The scene (Depth3Scene)
 * starts from depth3_scene_default (halls' late afternoon: a sky, a sun,
 * ambient light, fog and shadows); the caller then sets the eye and the
 * view each frame, and whatever light and air are its own.
 *
 * Example (from halls/game/world_draw.c):
 *     static Depth3 g_depth;                       // one for the run
 *     (void)depth3_init(&g_depth, renderer_gpu(r)); // once, on a frame with a GPU
 *     if (depth3_begin(&g_depth, r)) {
 *         Depth3Scene scene;
 *         depth3_scene_default(&scene);            // then eye, view, time ... (halls fills its own)
 *         depth3_polygon(&g_depth, pts, 4, normal, color, 0.0f, DEPTH3_PATTERN_PANELS);
 *         depth3_end_casters(&g_depth);             // the gun in hand casts no shadow
 *         depth3_end(&g_depth, r, &scene);
 *     }
 *     depth3_shutdown(&g_depth);                   // in the GPU shutdown hook
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "render/gpu_staging.h"     /* the transfer buffer kept for uploads */
#include "render/texture_array.h"   /* the detail pictures' array texture */
#include "render3d/math3d.h"
#include "render3d/orient3d.h"       /* Basis3: the camera's orientation (Depth3Scene.view) */
#include "render3d/depth3d_cull.h"   /* Depth3Cull: what depth3_end leaves out of each pass */
#include "render3d/wormhole3d.h"     /* WORMHOLE3_TABLE: the wormhole's bending, kept in Depth3 */
#include "render3d/depth3d_air.h"    /* Depth3Air: a planet's air seen from the ground to orbit (Depth3Scene.air) */
#include "render3d/depth3d_ground.h" /* Depth3Ground: close-up detail on natural ground (Depth3Scene.ground) */
#include "render3d/depth3d_gpu_run.h" /* Depth3GpuRun: copies whose instances a compute shader wrote */

/* One vertex as the GPU sees it (engine_depth3d.vert's inputs, in this order). */
typedef struct Depth3Vertex {
    float x, y, z;        /* the point in the world */
    float nx, ny, nz;     /* the face's normal: length 1, pointing out of it (the side that is lit) */
    float r, g, b;        /* the surface's own colour (albedo), 0..1 */
    float emissive;       /* its own glow: 0 = none; the colour times this is added, unlit (may exceed 1: it blooms) */
    float pattern;        /* a MATERIAL CODE (depth3_material_code): the DEPTH3_PATTERN_ the shader draws,
                           * and the detail picture over it with its strength; the pattern alone if none.
                           * Its shine (depth3_material_shine) or its textured SURFACE
                           * (depth3_material_surface, render3d/depth3d_surface.h) are added to it */
    float see_through;    /* 0 = solid (the default a zeroed vertex gets) .. 1 = invisible: SCREEN-DOOR
                           * transparency, see depth3_set_see_through; DEPTH3_VEIL + 0..1: the same
                           * see-through on a VEIL, which never casts a shadow (its corners may differ) */
} Depth3Vertex;

/* A VEIL's see-through is stored as DEPTH3_VEIL plus its value (engine_depth3d.frag
 * takes it off again). A veil's corners differ (a soft puff is thick in the
 * middle and gone at its rim), and the shadow pass decides corner by corner
 * (a see-through over a half: no shadow), so a triangle half in, half out
 * would cast a torn sliver: marked as a veil, none of its corners casts. */
#define DEPTH3_VEIL 2.0f

/* The surface details engine_depth3d.frag draws per pixel (its PATTERN_ constants). */
typedef enum Depth3Pattern {
    DEPTH3_PATTERN_PLAIN,     /* the albedo only */
    DEPTH3_PATTERN_PANELS,    /* wall panels 2 x 1 with seams, each a little different */
    DEPTH3_PATTERN_GRATING,   /* floor plates 1 x 1 with seams and a fine grating */
    DEPTH3_PATTERN_LAVA,      /* flowing molten crust (animated; give it emissive) */
    DEPTH3_PATTERN_ROCK,      /* noisy natural rock */
    DEPTH3_PATTERN_SKY,       /* the sky by direction: stars, nebula, the planet; unlit, no fog */
    DEPTH3_PATTERN_STRIPES,   /* diagonal hazard stripes over the albedo */
    DEPTH3_PATTERN_SAND,      /* wind-blown dust: mottled, with ripples on faces looking up */
    DEPTH3_PATTERN_HULL,      /* painted plating: big panels, seams, an accent stripe low on walls */
    DEPTH3_PATTERN_GLASS,     /* glowing glass panels in a frame grid (give it emissive) */
} Depth3Pattern;

/* SURFACE DETAIL TEXTURES. Over the pattern, a face may have a DETAIL: a
 * greyscale picture of fine wear (grime, scratches, grain, pores) that
 * shades its colour a little lighter or darker round 1.0 and tilts its
 * normal a little (a faint relief in the light). Detail number 0 is none;
 * 1..DEPTH3_MAX_DETAILS are the pictures depth3_load_details was given, in
 * order. There are no UVs to author: the shader projects the picture onto
 * the face from its WORLD position along the three axes ("triplanar"),
 * blending the projections by how much the face looks along each, so walls,
 * floors, ramps and round shapes all get it, at one scale in metres.
 *
 * NO VERTEX GROWTH: a vertex's 'pattern' float carries the detail number
 * and its strength beside the pattern (depth3_material_code): a whole
 * number below 2^24, so a float holds it exactly. A picture that is
 * missing leaves its detail flat: the face is drawn as without it. */
enum {
    DEPTH3_MAX_DETAILS = 8,          /* detail pictures at most (numbers 1..8) */
    DEPTH3_DETAIL_SIZE = 1024,       /* every picture is made this square in the texture (scaled to it) */
    DEPTH3_CODE_DETAIL = 16,         /* material code = pattern + 16 * detail + 256 * strength step */
    DEPTH3_CODE_STRENGTH = 256,
    DEPTH3_STRENGTH_STEPS = 63,      /* strength 0..DEPTH3_STRENGTH_MAX in this many steps */
    DEPTH3_CODE_SHINE = 16384,       /* + 16384 * (shine step + 8 * gloss step): depth3_material_shine */
    DEPTH3_SHINE_STEPS = 7,          /* shine and gloss 0..1 in this many steps each */
    DEPTH3_CODE_NIGHT = 2097152,     /* + 2^21: the glow shows only where the sun is down (depth3_material_night,
                                      * render3d/depth3d_air.h); above every shine and surface number */
};
#define DEPTH3_STRENGTH_MAX 2.0f

/* Which sky PATTERN_SKY paints (engine_depth3d.frag's SKY_ constants). */
typedef enum Depth3Sky {
    DEPTH3_SKY_SPACE,        /* black space: point stars, a galaxy band, nebulae, the sun, the planet */
    DEPTH3_SKY_ATMOSPHERE,   /* a planet's sky: the fog colour at the horizon to 'sky_zenith' overhead,
                              * the sun's disc and glow, a ringed planet seen through the air, drifting clouds */
} Depth3Sky;

/* Vertices a frame: 3 per triangle, so about 87,000 triangles; 48 bytes each
 * (12.6 MB of GPU buffer, once). */
enum { DEPTH3_MAX_VERTICES = 262144 };
/* Lights given with the scene (Depth3Scene.lights). Many more, and spot
 * lights, are added with depth3_add_light (render3d/depth3d_lights.h); both
 * kinds are shaded the same way, by clusters of the view. */
enum { DEPTH3_MAX_LIGHTS = 16 };

/* A POINT LIGHT for this frame's scene (Depth3Scene.lights): a copied value,
 * nothing owned; props3_lamp_post returns one for a lamp it draws. */
typedef struct Depth3Light {
    Vec3  pos;        /* where it is, in the world */
    float radius;     /* it lights nothing farther than this; its strength falls smoothly to 0 there */
    Color color;      /* HDR: 1 is bright; a is unused */
} Depth3Light;

/* A BLACK HOLE in the sky (Depth3Scene.hole), drawn by the sky's shader
 * with real optics: a Schwarzschild hole (not turning) bending the light
 * round it (its shadow, the photon ring, the sky behind it bent), and a thin
 * accretion disc seen direct and bent over the top and under the bottom of
 * the shadow, Doppler-boosted and redshifted (one side brighter and bluer),
 * its streaks and hot spots carried round by their orbits. The physics, its
 * units and what is approximated: render3d/blackhole3d.h. A sky object like
 * the planet (both may be drawn): only the sky's pixels run it, and only
 * those within about six shadow radii trace rays (at most BLACKHOLE3_STEPS
 * steps each); the rest of the sky pays a few multiplications. Fog never
 * covers the sky; in a planet's air (DEPTH3_SKY_ATMOSPHERE) the disc shines
 * through the air as the planet does, and the shadow, which a real air's
 * light in front would hide by day, darkens the day sky by half: it reads by
 * day and is the brightest thing in the night sky. Not seen in water's
 * reflections. A zeroed one (depth3_scene_default's) is no hole.
 * depth3_black_hole_default fills one: a 0.05 rad shadow (a hole of 1e9
 * suns about 1,000 AU away), a tilted disc out to 25 M. */
typedef struct Depth3BlackHole {
    Vec3   dir;          /* towards it (normalised by depth3_end) */
    float  radius;       /* the SHADOW's angular radius, radians (0: no hole; at most BLACKHOLE3_MAX_ANGLE, 0.6);
                          * the observer's distance follows from it: 0.05 rad is 103 M */
    Vec3   disc_normal;  /* the disc's axis: seen from that side it turns anticlockwise (normalised; zero: straight up) */
    float  disc_outer;   /* the disc's outer edge, in M (the ISCO, 6 M, is its inner; <= 6: no disc; at most 50 M
                          * and half the observer's distance). It also sets how much of the sky is traced */
    float  brightness;   /* the hottest ring's brightness seen unshifted (HDR: above 1 blooms; 0: a dark disc) */
    float  temperature;  /* the hottest ring's temperature, kelvin (its colour: 6,500 white; <= 0: 9,000) */
    float  mass;         /* solar masses: how fast the disc turns for the clock (<= 0: 1e9, an inner orbit in 5.3 days) */
    double clock;        /* seconds of the disc's own time; a game may run it faster than its own (a time-lapse) */
} Depth3BlackHole;

/* A WORMHOLE in the sky (Depth3Scene.wormhole), drawn by the space sky's
 * shader with real optics (render3d/wormhole3d.h): a sphere that shows
 * ANOTHER SKY through it (its own galaxy band and stars, the whole of it
 * crowded in towards the edge), a thin ring at the edge where both skies
 * wind round the throat, this sky bent a little round it, and a soft glow
 * (art, not physics). Only the sky's pixels run it, and each pays a lookup
 * in a table of the bending (WORMHOLE3_TABLE entries), not a traced ray.
 * The tables for every size are made when a lens is first seen (a third of
 * a second or so, once): after that, growing or shrinking (a wormhole flown
 * towards) costs nothing. Drawn in space's sky only (DEPTH3_SKY_SPACE); not seen in water's
 * reflections. It lights nothing: a game that wants its glow on the walls
 * adds a light. A zeroed one (depth3_scene_default's) is no wormhole;
 * depth3_wormhole_default fills one worth seeing. */
typedef struct Depth3Wormhole {
    Vec3  dir;            /* towards it (normalised by depth3_end) */
    float radius;         /* the sphere's angular radius, radians (0: none; 1e-3 .. WORMHOLE3_MAX_ANGLE, 0.6) */
    float lens;           /* how gently the throat flares out, in throat radii (WORMHOLE3_MIN_LENS ..
                           * WORMHOLE3_MAX_LENS): 0.05 a crisp sphere and a thin ring, 1 a wide halo of bent stars */
    Color glow;           /* the soft glow round the edge: colour times strength, HDR (0: none) */
    float glow_width;     /* radians from the edge over which the glow falls to a third (<= 0: a tenth of radius) */
    /* THE FAR SIDE'S SKY: another galaxy's band and stars, drawn as this sky's (Depth3Look) are */
    Color far_galaxy;     /* its band's glow (rgb) */
    float far_width;      /* its band's half thickness (sine of a latitude; <= 0: this sky's) */
    Vec3  far_axis;       /* the pole of its band's plane (normalised; zero: square to this sky's) */
    float far_stars;      /* its stars' brightness over this sky's (<= 0: 1) */
    Color far_nebula;     /* rgb: the colour of its nebulae, a: how much of its sky they cover (0: none) */
} Depth3Wormhole;

/* What the shader needs to know about this frame's scene. */
typedef struct Depth3Scene {
    Vec3  eye;
    /* The camera's ORIENTATION: where its right, up and forward (the way it
     * looks) point in the world, each of length 1 and at right angles
     * (render3d/orient3d.h). Any orientation, rolled too. A camera that only
     * turns and nods: basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f) (yaw 0
     * looks north, +z; pitch > 0 looks down, as View3). A craft that keeps
     * a Quat: quat_to_basis(q). A basis that is not orthonormal skews the
     * picture (basis3_orthonormalise tidies one). A MIRRORED basis
     * (basis3_mirrored: right = forward x up) draws a right-handed world
     * as it is seen (x right, y up, z towards the viewer): the pass culls
     * nothing by winding, and its camera-facing quads keep their
     * pictures' right way round. */
    Basis3 view;
    float fov_x;            /* the horizontal field of view, radians */
    float near;             /* nothing nearer than this is drawn (the game's units); > 0 */
    float time;             /* seconds, for animated patterns */
    Color fog;              /* the colour far things fade into */
    float fog_density;      /* per unit of distance: 0 = no fog */
    Vec3  sun_dir;          /* TOWARDS the sun (normalised by depth3_end) */
    Color sun;              /* its light (0: none) */
    Color ambient;          /* light from everywhere */
    Color sky_up;           /* extra ambient on faces looking up (light from the sky) */
    Vec3  planet_dir;       /* the planet in the sky (PATTERN_SKY): its direction ... */
    float planet_radius;    /* ... and angular radius, radians (0: no planet) */
    Color planet_color;
    Depth3BlackHole hole;   /* a black hole in the sky (PATTERN_SKY; both skies): radius 0, none */
    Depth3Wormhole wormhole;   /* a wormhole in the sky (PATTERN_SKY; space's sky only): radius 0, none */
    int   sky;              /* a Depth3Sky */
    float sky_box;          /* the engine's own sky: a box this far round the eye, drawn with the sky pattern
                             * AFTER everything opaque, so only the pixels nothing covers run the sky's shader.
                             * Must be farther than anything drawn (it hides what is beyond it). 0: none (a
                             * game may draw its own faces with DEPTH3_PATTERN_SKY; they are drawn first). */
    Color sky_zenith;       /* DEPTH3_SKY_ATMOSPHERE: the sky's colour straight up (the horizon is 'fog') */
    /* REFLECTIONS (render3d/depth3d_reflect.c): the sky drawn into a CUBE MAP
     * round the eye, which shiny faces (depth3_material_shine) mirror. Made
     * again only when the sky changes (its colours, sun, planet, black hole,
     * wormhole; not the eye's moving or a black hole's disc turning). Needs
     * the engine's sky box (sky_box > 0): it is what is drawn into the cube. */
    int   sky_cube;            /* texels a side of each of its six faces, kept between 16 and 1024 (0: no reflections;
                                * shiny faces still take their highlights) */
    float reflect_strength;    /* how bright the reflections are (1: as the sky; 0: none) */
    float reflect_studio;      /* THE STUDIO: shiny faces also mirror a photographer's studio (a dark floor, grey
                                * walls, a soft lamp overhead, a strip of light on one wall: a formula of the
                                * direction, engine_lit3d.glsl's studio_light), times this. For a world whose sky
                                * is black (space), where a mirror would show nothing; needs no cube map. 0: none */
    /* SUN SHADOWS: a square shadow map fitted round the eye (depth3_shadow_matrix). */
    int   shadow_map_size;     /* texels a side, kept between 64 and 8192 (0: no shadows; the map is then tiny and unused) */
    float shadow_range;        /* metres from the NEAR map's middle to its edge (sharp shadows) */
    float shadow_far_range;    /* the same for the FAR map round it (softer); farther away, no shadow */
    float shadow_depth;        /* metres the map reaches towards and away from the sun, from its middle */
    float shadow_normal_bias;  /* metres a point is moved out along its normal before the test (no "acne") */
    float shadow_slope_bias;   /* depth bias scaled by a face's slope to the sun (the shadow pipeline's) */
    float shadow_strength;     /* 0..1: how much of the sun a shadow takes away */
    /* THE AIR: clouds (DEPTH3_SKY_ATMOSPHERE only), height fog, the sun's glow in the fog. */
    float cloud_speed;         /* metres a second the clouds drift */
    float cloud_cover;         /* 0..1: how much of the sky they cover */
    float fog_falloff;         /* per metre: the fog thins this fast with height above y = 0 (0: even) */
    float sun_scatter;         /* how much the fog takes the sun's colour, looking towards it */
    /* SURFACE DETAIL (depth3_load_details): */
    float detail_strength;     /* all details' shading times this (0: flat, as with no pictures) */
    float detail_bump;         /* how much a detail tilts the normal (0: shading only) */
    float detail_tile[DEPTH3_MAX_DETAILS];   /* metres one repeat of detail 1, 2... covers (0 counts as 2) */
    /* SPECULAR ANTI-ALIASING: a shiny face's highlight (depth3_material_shine, a
     * textured surface's or a model's) is widened and dimmed where its normal
     * changes within one pixel (fine relief seen from afar or at a grazing
     * angle), which otherwise glitters from frame to frame (engine_lit3d.glsl,
     * antialiased_gloss). 1: as measured (depth3_scene_default); 0: off, every
     * highlight as sharp as its gloss says; above 1 widens more. */
    float specular_aa;
    /* AMBIENT OCCLUSION (render3d/depth3d_ao_internal.h): corners, creases and the ground under a thing get less
     * of the ambient light, worked out from the picture's depth and laid on the opaque picture before anything
     * blended. 'ambient_occlusion' is its strength: 0 none (depth3_scene_default), 1 as measured, up to 2;
     * 'ambient_occlusion_radius' how far, in metres, a thing shades what is near it (0: half a metre): about a
     * third of the size of the things in view. The LOW quality preset turns it off (depth3_scene_quality). */
    float ambient_occlusion;
    float ambient_occlusion_radius;
    /* THE HIGHLIGHT'S CEILING: the brightest a highlight of the sun or a lamp may be, in units of that light's
     * own brightness. A polished face's highlight is 65 times its light by the rule (a point of light seen in a
     * mirror); a light with a size is mirrored as a disc no brighter than itself. 6 (depth3_scene_default); 0: no
     * ceiling (engine_lit3d.glsl, highlight). */
    float highlight_max;
    Depth3Light lights[DEPTH3_MAX_LIGHTS];
    int   light_count;
    /* LIGHTS FADE with their distance from the eye: gone at this many metres,
     * fading over the last fifth (0: they never fade; a Depth3Lamp may have
     * its own). It also sets how deep the light clusters reach (depth3d_lights.h). */
    float light_fade_distance;
    /* A PLANET'S AIR seen from anywhere, the ground to orbit (render3d/depth3d_air.h): a shell
     * of scattering air round a planet, taking over from the sky and fog above as the eye
     * climbs. radius 0 (depth3_scene_default's): none, the sky and fog as above. */
    Depth3Air air;
    /* CLOSE-UP DETAIL ON NATURAL GROUND (render3d/depth3d_ground.h): faces whose vertices
     * name a kind of ground (a planet's, planet_surface3d.h) get grass, fields, sand, rock
     * and snow drawn per pixel. depth3_scene_default's: depth3_ground_default; strength 0: none. */
    Depth3Ground ground;
} Depth3Scene;

/* THE LOOK: the numbers the shaders draw with inside a pattern and the sky,
 * a game's own choice (depth3_set_look). depth3_look_default fills the
 * engine's values; a game changes what it wants. Sizes are in metres (the
 * world's units), colours 0..1 (a is unused). */
typedef struct Depth3Look {
    /* PATTERNS (Depth3Pattern): */
    float panel_width, panel_height;       /* PANELS: one wall panel (2 x 1) */
    float rib_width, rib_height;           /* PANELS: the faint ribs across them (0.5 x 4) */
    float plate_size;                      /* GRATING: one floor plate (1) */
    float grating_size;                    /* GRATING: the fine grating's spacing (0.125) */
    float hull_width, hull_height;         /* HULL: one painted plate (3 x 1.5) */
    float hull_band_low, hull_band_high;   /* HULL: the paint band on walls, heights above y = 0 (0.85 .. 1.2) */
    Color hull_band;                       /* HULL: its colour (an orange) */
    float stripe_repeat;                   /* STRIPES: stripes a metre, diagonally (1.25) */
    Color stripe_dark;                     /* STRIPES: the dark ones' colour */
    float glass_frame;                     /* GLASS: the frame grid's spacing (1) */
    /* THE SPACE SKY (DEPTH3_SKY_SPACE): stars as points a pixel or two
     * across at any resolution (three layers, few bright, many faint), a
     * galaxy's band with dust lanes, clouds of nebula and the sun's disc
     * with its glare; all by direction, so the sky never moves with the eye. */
    Color space;                           /* the black of space */
    Color stars;                           /* tints every star (HDR: they are times star_brightness) */
    float star_share;                      /* the share of the finest layer's cells holding a star (0.25) */
    float star_brightness;                 /* the brightest stars' brightness (6) */
    float star_colour;                     /* 0..1: how far the stars' colours spread from white to blue and orange (0.8) */
    Color galaxy;                          /* the galaxy band's glow (HDR) */
    Vec3  galaxy_axis;                     /* the pole of the band's plane (normalised by depth3_end) */
    Vec3  galaxy_core;                     /* the way to its bright core (made square to the axis) */
    float galaxy_width;                    /* the band's half thickness, as the sine of a latitude (0.16) */
    float galaxy_dust;                     /* 0..1: how dark its dust lanes are (0.8) */
    Color nebula;                          /* the nebula clouds' first colour (HDR) */
    Color nebula2;                         /* and their second (the clouds blend between the two) */
    float nebula_amount;                   /* 0..1: how much of the sky the clouds cover (0.5; 0: none) */
    float sun_radius;                      /* the sun's disc, its angular radius in radians (0.0047, as seen from Earth; 0: none) */
    float sun_disc;                        /* the disc's brightness, times the scene's sun colour (40); 0: no sun
                                            * disc or halo in EITHER sky (the atmosphere's own too: a light that is
                                            * no sun, such as a black hole's disc at night) */
    float sun_glare;                       /* the glare round it, times the sun colour (1.2) */
    /* THE PLANET'S RINGS (both skies' planets; DEPTH3_SKY_ATMOSPHERE draws them): */
    Vec3  ring_axis;                       /* the rings' axis (normalised by the shader) */
    float ring_inner, ring_outer;          /* their extent, in planet radii (1.35 .. 2.35; inner >= outer: none) */
    float ring_gap;                        /* the dark gap in them, in planet radii (1.85) */
    /* THE CLOUDS (DEPTH3_SKY_ATMOSPHERE; their speed and cover are the scene's): */
    float cloud_height;                    /* the cloud layer's height, metres (600) */
    float cloud_scale;                     /* how fine they are: noise cells a metre (0.0035) */
    float wind_x, wind_z;                  /* the way they drift (times the scene's cloud_speed) */
    float cloud_shadow;                    /* how much of the sun a thick cloud's shadow takes away (0.55) */
    /* VEILS (shape_veil, render3d/shape3d.h): built on the CPU, so these are read there. */
    float veil_soft_edge;                  /* the share of a veil's radius over which it thins to nothing at its rim */
    float veil_near_fade;                  /* metres from the eye a veil starts thinning away (0: no fade) */
    float veil_near;                       /* metres from the eye it is gone: the scene's near plane */
} Depth3Look;

/* THE PASS: its GPU objects, its look and this frame's vertices. The caller
 * owns the struct itself (a static or a field, never copied while in use);
 * the fields are the pass's own: read 'dropped' and 'failed' to check a
 * frame, change nothing else by hand. Zeroed by depth3_init's failure and by
 * depth3_shutdown, so a zeroed Depth3 is a safe "no 3D pass". */
typedef struct Depth3 {
    SDL_GPUDevice *gpu;                        /* BORROWED: the App's device */
    /* OWNED GPU objects (depth3_init / depth3_shutdown). */
    SDL_GPUGraphicsPipeline *pipeline;
    SDL_GPUBuffer           *vertex_buffer;
    SDL_GPUTransferBuffer   *transfer;
    GpuStaging               staging;   /* OWNED: kept for uploads (a mesh's vertices): no GPU object made per upload */
    /* OWNED render targets, made again whenever the size changes. */
    SDL_GPUTexture *color;        /* the finished picture, read by the 2D batch (single-sampled) */
    SDL_GPUTexture *color_msaa;   /* drawn into when multisampling; resolved into 'color'. NULL without MSAA */
    SDL_GPUTexture *depth;
    Uint32 width, height;
    SDL_GPUSampleCount  samples;
    SDL_GPUTextureFormat depth_format;
    /* OWNED shadow objects (depth3d_shadow.c), made on the first frame and
     * again when the tuned size or bias changes. */
    SDL_GPUGraphicsPipeline *shadow_pipeline;
    SDL_GPUTexture          *shadow_map;       /* depth from the sun, read through shadow_sampler */
    SDL_GPUSampler          *shadow_sampler;   /* a COMPARE sampler: it answers "lit?" (0..1), filtered */
    SDL_GPUTextureFormat     shadow_format;
    Uint32                   shadow_size;      /* one cascade's texels a side (the texture is twice as wide) */
    float                    shadow_bias;      /* the slope bias shadow_pipeline was made with */
    /* OWNED detail pictures (depth3_load_details): one layer each in an
     * array texture (render/texture_array.h); a 1 x 1 flat one until they
     * are loaded. Its 'loaded' bit n set: detail n + 1 has its picture. */
    TextureArray             detail_map;
    SDL_GPUSampler          *detail_sampler;   /* filtered, mipmapped, repeating */
    /* OWNED objects for REFLECTIONS (render3d/depth3d_reflect.c): the sky's
     * cube map with its mipmaps (NULL until a scene asks for one), a 1-texel
     * stand-in bound while none is there or while the cube is drawn, their
     * sampler, the pipeline that draws the sky into a face, and what the sky
     * was when the cube was last drawn (a hash of its uniforms). */
    SDL_GPUTexture          *sky_cube;
    SDL_GPUTexture          *sky_cube_none;
    SDL_GPUSampler          *sky_cube_sampler;
    SDL_GPUGraphicsPipeline *sky_cube_pipeline;
    Uint32                   sky_cube_size;     /* texels a side of sky_cube (0: none) */
    Uint32                   sky_cube_levels;   /* its mipmaps, the full size included */
    Uint64                   sky_cube_key;      /* the sky it holds (0: nothing drawn yet) */
    bool                     sky_cube_none_clear;   /* the stand-in has been cleared to black */
    bool                     sky_cube_baking;   /* drawing into it now: the stand-in is bound in its place */
    /* The game's look (depth3_set_look): the engine's until it gives one. */
    Depth3Look               look;
    /* Where natural ground's frame is (depth3_ground_place, render3d/depth3d_ground.h) and
     * this frame's block of the ground's detail: kept until placed again. */
    Depth3GroundState        ground;
    /* OWNED objects for RETAINED MESHES (render3d/depth3d_mesh.h), made by
     * the first depth3_mesh_init on this pass (NULL until then, so a game
     * with no meshes pays nothing): their pipelines (the shadow one made
     * with the shadow map), the GPU buffer of this frame's instances and its
     * transfer buffer, and the CPU list depth3_mesh_draw appends to
     * (DEPTH3_MAX_INSTANCES entries, allocated once; its type is private
     * to depth3d_mesh.c, hence only a pointer to a declared struct here). */
    SDL_GPUGraphicsPipeline   *mesh_pipeline;
    SDL_GPUGraphicsPipeline   *mesh_shadow_pipeline;
    bool                       mesh_shadow_failed;   /* it could not be made (logged once): meshes cast no shadows */
    Uint32                     mesh_ids;             /* meshes made on this pass so far: the next one's Depth3Mesh.id is one more */
    SDL_GPUBuffer *instance_buffer; SDL_GPUTransferBuffer *instance_transfer;   /* this frame's instances, and their upload */
    struct Depth3InstanceItem *instances;
    Uint32                     instance_count;      /* instances this frame */
    Uint32                     instances_dropped;   /* instances (and terrain draws) refused this frame: should stay 0 */
    Uint32                     instances_anchored;  /* copies of ANCHORED meshes added this frame (collecting passes too) */
    Depth3GpuRun gpu_runs[DEPTH3_MAX_GPU_RUNS]; Uint32 gpu_run_count;   /* this frame's (render3d/depth3d_gpu_run.h) */
    /* OWNED objects for the GPU GROUND (render3d/depth3d_terrain.h), made by
     * the first depth3_terrain_init on this pass: its pipelines and the list
     * of this frame's terrain draws (DEPTH3_MAX_TERRAINS, allocated once). */
    SDL_GPUGraphicsPipeline   *terrain_pipeline;
    SDL_GPUGraphicsPipeline   *terrain_shadow_pipeline;
    bool                       terrain_shadow_failed;   /* it could not be made (logged once): the ground casts no shadows */
    struct Depth3TerrainItem  *terrains;
    int                        terrain_count;       /* terrain draws this frame */
    /* CULLING (render3d/depth3d_cull.h): worked out by depth3_end; its
     * 'counts' say what this frame's passes left out. */
    Depth3Cull                 cull;
    /* OWNED lists for MANY LIGHTS (render3d/depth3d_lights.h), made by
     * depth3_init: two GPU storage buffers, their transfer buffer, and the
     * CPU's lists (allocated once; private to depth3d_lights.c). Read the
     * counts after depth3_end: lights shaded, lights left out (over
     * capacity: the least important; should stay 0), and (box, light)
     * pairs left out when the lists were full. */
    struct Depth3LightSet     *light_set;
    Uint32                     lights_shaded;
    Uint32                     lights_dropped;
    Uint32                     light_refs_dropped;
    /* OWNED objects for WATER (render3d/depth3d_water.h), made by
     * depth3_water_init (NULL until then): its pipeline, ring grid and the
     * frame's queue (DEPTH3_MAX_WATERS), in a struct private to depth3d_water_gpu.c. */
    struct Depth3WaterPass    *water;
    int                        water_count;         /* water draws this frame */
    /* OWNED: a planet's SEA (render3d/depth3d_sea.h), made by depth3_sea_init
     * (NULL until then): the frame's copy of its numbers, in a struct
     * private to depth3d_sea.c. */
    struct Depth3SeaPass      *sea;
    int                        sea_count;           /* sea draws this frame (0 or 1) */
    Uint32                     sea_refused;         /* near sea meshes refused as out of bounds since depth3_init (logged once) */
    /* OWNED objects for TEXTURED MODELS (render3d/depth3d_model.h), made by
     * the first depth3_model_init or depth3_material_init on this pass (NULL
     * until then): their pipelines, sampler and the frame's list
     * (DEPTH3_MAX_MODEL_DRAWS), in a struct private to depth3d_model.c. */
    struct Depth3ModelPass    *model;
    Uint32                     model_count;         /* model copies this frame */
    /* OWNED objects for SKINNED COPIES (render3d/skin3d.h), made by the
     * first skinned mesh or pose put on this pass (NULL until then), in a
     * struct private to render3d/skin3d_internal.h. */
    struct Skin3Pass          *skin;
    Uint32                     skin_count;          /* skinned copies this frame */
    /* OWNED textured SURFACES (render3d/depth3d_surface.h), made by
     * depth3_init: two array textures (1 x 1 until depth3_load_surfaces)
     * and each surface's look, in a struct private to depth3d_surface.c. */
    struct Depth3SurfaceSet   *surface_set;
    /* OWNED objects for the BLENDED sub-pass (render3d/depth3d_blend.h:
     * smoke, fire, beams, glass), made by the first blended quad (NULL until
     * then): the frame's list of quads and its GPU objects, in a struct
     * private to depth3d_blend.c and depth3d_blend_gpu.c. Then this frame's
     * count, how many were refused (the list was full: should stay 0), and
     * the state depth3_begin resets (depth3_set_blend, depth3_blend_set_soft,
     * depth3_blend_set_lamps). */
    struct Depth3BlendPass    *blend;
    Uint32                     blend_count;
    Uint32                     blend_dropped;
    int                        blend_mode;
    float                      blend_soft;
    bool                       blend_lamps;
    /* OWNED objects for VOLUMES (render3d/depth3d_volume.h), made by the
     * first volume (NULL until then): the frame's list and the pipeline, in
     * a struct private to depth3d_volume.c and depth3d_volume_gpu.c. Then
     * this frame's count and how many were refused (should stay 0). */
    struct Depth3VolumePass   *volume;
    Uint32                     volume_count;
    Uint32                     volume_dropped;
    /* OWNED objects for POINT SETS (render3d/depth3d_points.h), made by the
     * first set (NULL until then): the frame's list and the pipeline, in a
     * struct private to depth3d_points.c and depth3d_points_gpu.c. Then this
     * frame's count and how many were refused (should stay 0). */
    struct Depth3PointsPass   *points;
    Uint32                     points_count;
    Uint32                     points_dropped;
    /* OWNED: HEIGHT FIELDS (render3d/depth3d_field.h): list and pipeline (NULL until a field); count, refused (stays 0). */
    struct Depth3FieldPass    *field;
    Uint32                     field_count, field_dropped;

    /* This frame's vertices: the mapped transfer buffer, or the caller's array (collecting). */
    Depth3Vertex *vertices;
    Uint32        count, capacity;
    Uint32        dropped;        /* vertices refused this frame (the buffer was full): should stay 0 */
    Uint32        cast_end;       /* vertices before this cast shadows (depth3_end_casters); all by default */
    Uint32        sky_count;      /* this frame's own sky box: its vertices, after 'count' in the buffer (0: none) */
    float         see_through;    /* what depth3_polygon gives its vertices (depth3_set_see_through); 0 each frame */
    int           detail;         /* ... and the detail and its strength (depth3_set_detail); none each frame */
    float         detail_strength;
    float         shine_code;     /* ... and the shine (depth3_set_shine), as depth3_material_shine adds it; none each frame */
    int           surface;        /* ... and the textured surface (depth3_set_surface, render3d/depth3d_surface.h); none each frame */
    /* PATTERN SPACES (render3d/depth3d_space.h): the runs of this frame's
     * vertices whose pictures are placed in a space of their own (OWNED: a
     * list private to depth3d_space.c, allocated by the first run on a pass
     * with a GPU), how many runs, how many were refused (the list was full:
     * should stay 0), and the run that is open now. */
    struct Depth3SpaceRun *space_runs;
    Uint32        space_count;
    Uint32        spaces_dropped;
    Uint32        space_first;    /* the open run's first vertex */
    float         space_rows[12]; /* ... and its space: world to it, three rows of four */
    bool          space_on;       /* a run is open (depth3_set_space) */
    bool          collecting;     /* no GPU: depth3_begin_collect */
    bool          in_frame;       /* between depth3_begin and depth3_end */
    bool          failed;         /* the last depth3_end drew no scene: its shadow map or pass failed (logged) */
    /* The wormhole's bending at WORMHOLE3_ROWS sizes (wormhole3_rows), kept
     * between frames: made again only when the scene's wormhole changes its
     * lens (a third of a second or so); a change of size costs nothing. */
    float         worm_rows[WORMHOLE3_ROWS * WORMHOLE3_TABLE];
    float         worm_lens;      /* the lens they were made for (0: not made) */
} Depth3;

/* Makes the pipeline and buffers on 'gpu' (BORROWED: kept in d->gpu, so it
 * must outlive the Depth3), with the engine's look. 'd' is zeroed first.
 * On purpose: init takes a Depth3 whose memory may never have been set (it
 * cannot tell old GPU objects from leftover bytes), so it releases nothing:
 * a Depth3 that was initialised already must be given to depth3_shutdown
 * before a second depth3_init, or its GPU objects leak. False
 * (logged) if the GPU lacks what is needed or 'gpu' is NULL; the Depth3 is
 * then left zeroed and depth3_begin refuses. */
bool depth3_init(Depth3 *d, SDL_GPUDevice *gpu);
/* Releases every GPU object and zeroes 'd'; safe on a zeroed or collecting
 * Depth3 (a collecting one is only zeroed: its buffer stays the caller's). */
void depth3_shutdown(Depth3 *d);

/* Fills '*scene' (out: every byte written) with the scene a game starts
 * from: the halls example's late afternoon (its game/world_draw.c and
 * data/tuning.cfg). The eye at the origin looking north, level (the view
 * is basis3_identity(): a zeroed basis would look nowhere), 96 degrees
 * across, nothing nearer than 0.05, time 0; a warm sun (1.25, 1.08, 0.88)
 * from (0.45, 0.72, 0.40), a little ambient (0.10, 0.11, 0.13) and sky light
 * (0.10, 0.13, 0.18); the planet's sky (DEPTH3_SKY_ATMOSPHERE): a blue
 * zenith (0.20, 0.36, 0.68) over a grey-blue haze (0.46, 0.52, 0.62)
 * 0.012 dense a metre, thinning 0.04 a metre up, 0.7 of it taking the
 * sun's colour; a ringed planet low in the north-west; clouds over 0.4 of
 * the sky drifting at 6 m/s; shadows from a 2048 map, sharp to 30 m and soft
 * to 90, 150 m deep, biases 0.03 and 1.5, strength 0.85; detail pictures at
 * strength 1 with a bump of 0.4, each over 2 m; specular anti-aliasing on; no point lights; natural
 * ground's detail as depth3_ground_default (render3d/depth3d_ground.h). A filled
 * pointer rather than a returned value, as depth3_look_default: the struct
 * is large (its lights array). Each frame:
 *     Depth3Scene scene;
 *     depth3_scene_default(&scene);
 *     scene.eye = eye;
 *     scene.view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);   // or quat_to_basis(q)
 *     scene.time = time; */
void depth3_scene_default(Depth3Scene *scene);

/* A QUALITY PRESET (a HostQuality of core/host_settings.h: 0 LOW, 1 MEDIUM,
 * 2 HIGH, 3 ULTRA; out of range counts as HIGH) laid over a scene the
 * caller has filled, just before depth3_end. HIGH changes nothing: the
 * engine's look, and the caller's own numbers. The others only LIMIT or
 * RAISE, so calling it twice is calling it once:
 *   shadow map (shadow_map_size, when shadows are on): LOW at most 1024
 *     texels a side (a quarter of HIGH's GPU memory and fill), MEDIUM at
 *     most 1536, ULTRA at least 4096 (sharper edges, four times HIGH's);
 *   the far shadow map's reach (shadow_far_range): LOW at most twice the
 *     near one's (less drawn into it; farther away, no shadow);
 *   the sky's cube map for reflections (sky_cube, when on): LOW at most
 *     64 a side, MEDIUM at most 128, ULTRA at least 512;
 *   natural ground's close-up detail (ground.reach): LOW at most 1.5 km,
 *     MEDIUM at most 2.5 km (fewer pixels run its shader).
 * Pure: only the scene's numbers change; the pass makes its maps again at
 * the new sizes when it next draws. */
void depth3_scene_quality(Depth3Scene *scene, int quality);

/* Puts the scene's camera at 'eye', looking at 'target', with 'up' as the
 * way up as near as it can be: sets scene->eye and scene->view (an
 * orthonormal basis whose forward points exactly at the target; up is bent
 * to a right angle with it). An eye on the target looks north; an up along
 * the line of sight is replaced (basis3_orthonormalise). For a fixed view
 * of a place, such as a named debug view (core/snap.h, snap_view_is):
 *     if (snap_view_is("hub")) depth3_look_at(&scene, vec3(70.0f, 40.0f, 130.0f), hub_middle, vec3(0.0f, 1.0f, 0.0f)); */
void depth3_look_at(Depth3Scene *scene, Vec3 eye, Vec3 target, Vec3 up);

/* Fills '*hole' (out) with a black hole worth seeing: a 0.05 rad shadow (1e9
 * suns about 1,000 AU away) low in the south-east (15 degrees up), its disc tilted 15
 * degrees from edge on, out to 25 M, at 9,000 K and brightness 0.8, the clock
 * at 0. depth3_scene_default leaves the scene's hole off; a game turns it on
 * with its own: scene.hole = hole. */
void depth3_black_hole_default(Depth3BlackHole *hole);

/* Fills '*wormhole' (out) with a wormhole worth seeing: a 0.12 rad sphere low
 * in the north-east, a lens of 0.08 (a crisp sphere, a thin ring), a faint
 * blue-white glow, and a far side with a warm, wide galaxy band tilted to
 * this sky's and violet nebulae. depth3_scene_default leaves the scene's
 * wormhole off; a game turns it on with its own: scene.wormhole = wormhole. */
void depth3_wormhole_default(Depth3Wormhole *wormhole);

/* Fills '*look' (out) with the engine's look (Depth3Look's comments give each value). */
void depth3_look_default(Depth3Look *look);
/* The game's look from now on (copied: 'look' may go). depth3_init and
 * depth3_begin_collect start with the default. Cheap: a game whose look is
 * tuned may give it every frame. */
void depth3_set_look(Depth3 *d, const Depth3Look *look);

/* Starts this frame's 3D scene for renderer 'r' (between its begin and end
 * frame). The picture is made at the size the renderer drew its scene last
 * frame (renderer_scene_width; 1920 x 1080 before the first). False: nothing can
 * be drawn this frame (skip to the HUD): no GPU, a collecting renderer, no
 * command buffer, or the targets could not be made. Resets the frame's count,
 * 'dropped', the casters mark, see-through, detail, shine, surface and the
 * blended quads with their state (render3d/depth3d_blend.h). 'r' is BORROWED. */
bool depth3_begin(Depth3 *d, Renderer *r);

/* Adds one triangle: the three vertices are COPIED as given (the current
 * see-through and detail are not applied: set them in the vertices). Refused (counted in 'dropped') when
 * the frame's buffer is full or outside a frame. */
void depth3_triangle(Depth3 *d, const Depth3Vertex *a, const Depth3Vertex *b, const Depth3Vertex *c);

/* Adds 'count' vertices made before (whole triangles: a multiple of 3), at
 * once (copied): a part of the scene that does not change, kept by the caller. All
 * refused (counted in 'dropped') if they do not all fit, or if 'count' is
 * not a multiple of 3. */
void depth3_vertices(Depth3 *d, const Depth3Vertex *vertices, Uint32 count);

/* Adds a flat convex polygon of 'count' points (3..), in order round its
 * edge, as a fan of count - 2 triangles, all with the same normal and
 * material. 'points' is read only (copied into the frame); 'normal' should
 * be length 1, pointing out of the lit side. The see-through, detail, shine
 * and surface set last (depth3_set_see_through, depth3_set_detail,
 * depth3_set_shine, depth3_set_surface) go into every vertex.
 * Fewer than 3 points: nothing. */
void depth3_polygon(Depth3 *d, const Vec3 *points, int count, Vec3 normal, Color albedo, float emissive,
                    Depth3Pattern pattern);

/* SEE-THROUGH by "screen door": polygons added from now on (depth3_polygon,
 * and the shapes built on it) get this see-through, 0 (solid) .. 1 (gone).
 * Nothing is blended here (so nothing needs sorting, and a see-through face
 * still casts its shadow; what should be BLENDED, smoke, fire, a beam, glass,
 * is a quad of render3d/depth3d_blend.h): the
 * fragment shader instead leaves out that share of the pixels, in a fixed
 * 4 x 4 dither pattern, and the bloom and multisampling blur what is left
 * into a soft veil. Faces more than half see-through cast no shadow. Set it
 * back to 0 when done; depth3_begin does too. */
void depth3_set_see_through(Depth3 *d, float see_through);

/* SURFACE DETAIL: polygons added from now on get detail picture 'detail'
 * (1..DEPTH3_MAX_DETAILS; 0: none) at 'strength' (1: as tuned; clamped to
 * 0..DEPTH3_STRENGTH_MAX). Set it back to 0 when done; depth3_begin does too. */
void depth3_set_detail(Depth3 *d, int detail, float strength);

/* Loads the detail pictures (PNG, relative to the executable, as
 * texture_load): 'paths[i]' is detail i + 1; 'count' at most
 * DEPTH3_MAX_DETAILS. Each is read as grey, evened out (its average to the
 * middle, its spread to a fixed one, so one strength means the same on all)
 * and its slope worked out for the relief, then sent to the GPU with its
 * smaller copies (mipmaps: texture_array_load, render/texture_array.h). A
 * picture that is missing or unreadable is
 * logged and left flat: never an error. Called once, after depth3_init;
 * allocates only while loading. Returns how many loaded. */
int depth3_load_details(Depth3 *d, const char *const *paths, int count);

/* Vertices added from now on this frame cast NO shadow (the gun in the
 * player's hands: it is near the eye, not in the world). They are still
 * drawn and still receive shadows. */
void depth3_end_casters(Depth3 *d);

/* Records the frame's passes on the frame's command buffer and draws the picture into the
 * renderer's batch over the whole 1920 x 1080 game area. 'scene' is read
 * (not kept) and must not be NULL for a GPU frame. If no shadow map could be
 * made, the picture is only the fog colour that frame; if the main pass
 * could not begin, nothing is drawn. Either way d->failed is true after
 * that call (and the failure logged); false after any other depth3_end.
 * Outside a frame: nothing. A collecting Depth3 only ends the frame (its
 * vertices stay readable; 'failed' false). */
void depth3_end(Depth3 *d, Renderer *r, const Depth3Scene *scene);

/* ---- Pure helpers (no GPU; the tests use them) ---------------------------- */

/* The VIEW-PROJECTION matrix (16 floats, column by column as GLSL reads a
 * mat4) for 'scene' seen on a picture 'aspect' (width / height) wide: a
 * world point p goes to clip space as M * (p, 1). Reversed depth with no far
 * plane: clip z = near, clip w = the distance ahead, so depth = near / ahead.
 * 'out' (written): an array parameter is a pointer, so the caller's 16 floats are filled. */
void depth3_view_projection(const Depth3Scene *scene, float aspect, float out[16]);

/* Shadow maps a frame ("cascades"): a sharp NEAR one, and a FAR one round
 * it, side by side in one texture (near on the left). */
enum { DEPTH3_SHADOW_CASCADES = 2 };

/* The SUN's matrix (16 floats, as above) for 'scene' and a cascade (0 near,
 * 1 far): a world point goes to that map's clip space, x and y -1..1 across
 * it (a square 2 x its range wide, centred a little ahead of the eye, seen
 * along the sun's direction), z 0 (towards the sun) .. 1 (away), w 1. The
 * centre moves in whole texels only, so shadows do not shimmer as the eye
 * moves. The texel is that of the map as it is made: a shadow_map_size
 * below 64 counts as 64, above 8192 as 8192; 0 counts as 1024 for the
 * snapping. */
void depth3_shadow_matrix(const Depth3Scene *scene, int cascade, float out[16]);

/* A world point through that matrix: its place on a 1920 x 1080 screen
 * (y down) and its depth (near / ahead, 0..1). False if it is behind the
 * near plane. For tests and for placing 2D things (labels) over 3D ones.
 * 'screen' and 'depth' are out-parameters; either may be NULL. */
bool depth3_project(const Depth3Scene *scene, Vec3 p, Vec2 *screen, float *depth);

/* The number a vertex's 'pattern' float holds: the pattern, the detail
 * (0..DEPTH3_MAX_DETAILS) and its strength (0..DEPTH3_STRENGTH_MAX, to the
 * nearest of DEPTH3_STRENGTH_STEPS steps), packed as DEPTH3_CODE_ says.
 * With no detail it is just the pattern, as before details. */
float depth3_material_code(Depth3Pattern pattern, int detail, float strength);

/* A material code with SHINE added (render3d/depth3d_reflect.c): 'code'
 * (depth3_material_code's, or a bare pattern) plus how much of the face is a
 * mirror, 'shine' 0..1 (0: none, the face as before; 1: all mirror), and how
 * sharp the mirror is, 'gloss' 0..1 (0: satin, a soft sheen and wide
 * highlights; 1: polished, a sharp mirror and thin bright highlights), each
 * to the nearest of DEPTH3_SHINE_STEPS steps, packed as DEPTH3_CODE_SHINE
 * says. A shiny face mirrors the sky's cube map (Depth3Scene.sky_cube) and
 * takes the sun's and the lamps' highlights; its albedo tints what it
 * mirrors head on (a coloured metal), white at a grazing angle. */
float depth3_material_shine(float code, float shine, float gloss);

/* What depth3_polygon gives its vertices next: shine and gloss as
 * depth3_material_shine takes them (0, 0: none, the default each frame). */
void depth3_set_shine(Depth3 *d, float shine, float gloss);

/* The collecting mode: a Depth3 with no GPU writing into 'buffer' (BORROWED:
 * the caller keeps it alive), 'capacity' vertices (at most
 * DEPTH3_MAX_VERTICES are used). 'd' is zeroed first, with the engine's
 * look. depth3_begin then empties it and returns true; depth3_end does
 * nothing else. */
void depth3_begin_collect(Depth3 *d, Depth3Vertex *buffer, Uint32 capacity);
