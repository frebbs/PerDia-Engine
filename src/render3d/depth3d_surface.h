/* =============================================================================
 * render3d/depth3d_surface.h: textured SURFACES for walls, floors and ceilings
 *
 * OPTIONAL, beside the patterns and detail pictures of render3d/depth3d.h:
 * a game that loads no surface pays two 1-texel textures and a compare a
 * pixel.
 *
 * WHY. A face drawn by depth3_polygon is one colour with a PATTERN the
 * shader draws (seams, grating) and perhaps a grey DETAIL picture over it.
 * That is clean, never real. A SURFACE is a material made of pictures, as a
 * textured model's (render3d/depth3d_model.h): the COLOUR of brick, plaster
 * or rusted plate, its RELIEF (a normal picture: every mortar line and dent
 * catches the light), how much each texel SHINES, and where it GLOWS. A
 * face that names a surface takes all four from the pictures, at every
 * pixel, lit by everything the pass has: the sun and its shadows, every
 * lamp and spot light with its highlight, the fog, the sky's reflection.
 *
 * NO TEXTURE COORDINATES TO AUTHOR. A level is made of brushes, not of
 * unwrapped meshes, so the shader finds the place in the picture from the
 * WORLD: a wall facing east or west is read by (z, y), one facing north or
 * south by (x, y), a floor or a ceiling by (x, z), in metres over the
 * surface's TILE (the metres one repeat covers). Two brushes side by side
 * therefore continue each other's bricks with no seam, whatever their
 * sizes; a picture stands upright on a wall and reads the right way round
 * from the side it is seen from (depth3_surface_uv says exactly how). A
 * slanted face (a ramp, a round column) blends the two or three readings
 * it lies between ("triplanar"). The relief is turned with each reading,
 * so a dent is lit from the side the light is on, on every face
 * (depth3_surface_frame, depth3_surface_relief).
 *
 * ONE BATCH. All the surfaces are layers of two ARRAY textures
 * (render/texture_array.h), every layer the same size with its mipmaps,
 * read with the detail pictures' sampler (repeating, anisotropic). A
 * vertex's material code says which layer (depth3_material_surface), so
 * faces of every surface are drawn in the one draw the frame's polygons
 * already are: no draw call and no texture switch per material. Retained
 * meshes (render3d/depth3d_mesh.h) and the ground take the same codes; an
 * anchored mesh carries its surface with it.
 *
 * THE PICTURES are a Depth3MaterialPixels' (render3d/depth3d_model.h), so
 * one set serves a model or a surface:
 *   - the COLOUR picture: r, g, b the albedo (the pass's own colours, not
 *     sRGB-decoded), times the vertex's colour (white: as painted);
 *   - the SURFACE picture: r, g the normal's lean along u and v (128:
 *     none; depth3_model_lean_byte), b how much that texel shines, a how
 *     much it glows in its own colour.
 * From memory they are given so (a generator bakes them). From FILES a
 * surface is up to four PNGs, packed here into those two: colour, relief
 * (an ordinary normal map), shine (grey, or a roughness map turned over)
 * and glow (grey). They must repeat with no seam. A relief, shine or glow
 * file that is missing is logged and left flat; a surface whose COLOUR is
 * missing is logged and not loaded: its faces are drawn as before surfaces,
 * with their colour and pattern. Never an error.
 *
 * WHAT A SURFACED FACE KEEPS: its vertex colour (a tint), its emissive, its
 * see-through and a detail picture over it (grime on brick). What the
 * surface REPLACES: the pattern (drawn only while the surface is not
 * loaded) and the shine of depth3_set_shine (the surface's own look says
 * how it shines).
 *
 * LOADING WITHOUT A STALL. Decoding the files is the slow part: sixteen
 * surfaces at 1024 texels kept a game's first frame black for 0.8 s in a
 * Release build and 3 s in a Debug one. depth3_load_surfaces_begin starts
 * the same work on worker threads and returns: the faces keep their colour
 * and pattern (or the surfaces loaded before) until the pictures are ready,
 * and a later depth3_begin sends them to the GPU. depth3_load_surfaces is
 * the same work, waited for (still on the threads, so it is quicker than
 * one core's).
 *
 * OWNERSHIP AND LIFETIME: the Depth3 owns the two array textures (made
 * flat by depth3_init, replaced by a load, released by depth3_shutdown) and
 * a load on its way (render3d/depth3d_surface_internal.h: the decoded
 * files, both arrays' texels, the worker threads), freed once its pictures
 * are on the GPU: at start-up or a level's start, never in the game loop. The GPU memory is 10.7 bytes a texel of a
 * layer: 2.8 MB a surface at 512 texels a side, 11 MB at 1024, 45 MB at 2048.
 *
 * TESTS AND HEADLESS: on a collecting pass or one with no GPU nothing is
 * loaded; depth3_set_surface still writes the code into the vertices, and
 * the arithmetic (the code, the coordinates, the frame, the packing) is
 * pure. SURFACE (labs/game/lab_surface.c) is the lab.
 *
 * Example (as labs/game/lab_surface.c draws its room):
 *     Depth3SurfaceSource src[2];
 *     depth3_surface_sources_default(src, 2);
 *     src[0].colour = "assets/surfaces/brick_colour.png";       // surface 1, from files
 *     src[0].relief = "assets/surfaces/brick_relief.png";
 *     src[0].look.tile = 1.5f;                                   // one repeat every 1.5 m
 *     src[1].pixels = &baked;                                    // surface 2, from memory
 *     (void)depth3_load_surfaces(&g_pass, src, 2, 1024);         // once, after depth3_init (or _begin: not waited for)
 *     // each frame, between depth3_begin and depth3_end:
 *     depth3_set_surface(&g_pass, 1);
 *     depth3_polygon(&g_pass, wall, 4, normal, WHITE, 0.0f, DEPTH3_PATTERN_PANELS);
 *     depth3_set_surface(&g_pass, 0);                            // what follows is plain again
 * ============================================================================= */
#pragma once

#include "render3d/depth3d.h"
#include "render3d/depth3d_model.h"   /* Depth3MaterialPixels: a surface's pictures in memory */

/* The limits, and where a surface's number sits in a material code. */
enum {
    DEPTH3_MAX_SURFACES     = 32,        /* surfaces at most (numbers 1..32): an array texture's layers */
    DEPTH3_SURFACE_MIN_SIZE = 4,         /* every layer's texels a side: a power of two ... */
    DEPTH3_SURFACE_MAX_SIZE = 2048,      /* ... at most this (32 layers of it are one upload) */
    DEPTH3_CODE_SURFACE     = 1048576,   /* material code + 2^20: the shine's part holds a surface's number */
};

/* How one surface is laid and lit: the game's numbers, set when it is
 * loaded and changed at any time by depth3_surface_set_look. */
typedef struct Depth3SurfaceLook {
    float tile;      /* metres one repeat of the pictures covers (2 by default; <= 0 counts as 2) */
    float relief;    /* the normal picture's strength (1: as painted; 0: flat; up to 4) */
    float shine;     /* how much of a texel whose shine is 255 is a mirror, 0..1 (1 by default: the picture decides) */
    float gloss;     /* how sharp the mirror and the highlights are, 0..1 as depth3_material_shine's (0.5) */
    float glow;      /* the glow of a texel whose glow is 255, times its colour (1; above 1 blooms) */
} Depth3SurfaceLook;

/* Where one surface's pictures come from: memory ('pixels') or files (the
 * four paths, PNG, relative to the executable as texture_load's). Fill an
 * array of them with depth3_surface_sources_default first. Everything
 * pointed to is BORROWED for the call of depth3_load_surfaces. */
typedef struct Depth3SurfaceSource {
    const Depth3MaterialPixels *pixels;   /* the two pictures in memory (any square size: scaled by the nearest
                                           * texel); NULL: from the files below */
    const char *colour;                   /* the albedo. NULL or unreadable (and no 'pixels'): the surface is not loaded */
    const char *relief;                   /* a normal map: r the lean along u, g along v (128: none). NULL: flat */
    const char *shine;                    /* grey: white shines. NULL: matt */
    const char *glow;                     /* grey: white glows in the colour picture's colour. NULL: none */
    bool relief_green_up;                 /* the relief's green leans UP the picture (the OpenGL way: most generators');
                                           * false: down it, as v grows (the DirectX way, and depth3d_model.h's) */
    bool shine_is_roughness;              /* the shine file is a ROUGHNESS map: white is matt (turned over when packed) */
    Depth3SurfaceLook look;
} Depth3SurfaceSource;

/* The pictures of one surface as decoded files, for depth3_surface_pack
 * (all BORROWED; a picture with no pixels counts as not given). */
typedef struct Depth3SurfacePictures {
    TexturePixels colour, relief, shine, glow;
    bool relief_green_up, shine_is_roughness;   /* as Depth3SurfaceSource's */
} Depth3SurfacePictures;

/* Fills '*look' (out) with a surface's look as loaded when a game says
 * nothing: a repeat every 2 m, relief 1, shine 1, gloss 0.5, glow 1. */
void depth3_surface_look_default(Depth3SurfaceLook *look);

/* Zeroes 'count' sources (out) and gives each the default look: no
 * pictures yet; the caller then names each one's 'pixels' or files. */
void depth3_surface_sources_default(Depth3SurfaceSource *sources, int count);

/* Loads 'count' surfaces (1..DEPTH3_MAX_SURFACES): sources[i] becomes
 * surface i + 1. Every picture is scaled to 'size' texels square (a power
 * of two, DEPTH3_SURFACE_MIN_SIZE..DEPTH3_SURFACE_MAX_SIZE; by the nearest
 * texel, so make them at the size), packed, given its mipmaps and sent to
 * the GPU as the layers of two array textures; they replace the surfaces
 * loaded before, all of them. Called once after depth3_init, or again at a
 * level's start; never in the game loop (it allocates while loading).
 * Returns how many loaded (logged, with the time it took); those that did not (no colour
 * picture) are drawn with their faces' own colour and pattern. 0 and
 * nothing changed: a collecting pass or one with no GPU, bad arguments, no
 * memory, or the GPU refused. */
int depth3_load_surfaces(Depth3 *d, const Depth3SurfaceSource *sources, int count, Uint32 size);

/* The same load, NOT WAITED FOR: checks the arguments as depth3_load_surfaces
 * does, copies what it needs of 'sources' (borrowed for this call only:
 * the paths, the looks and the pictures in memory), and returns at once while worker threads decode the files, pack them and make
 * their mipmaps (one job a surface, core/jobs.h). Until every surface is
 * ready the faces are drawn as before: the surfaces loaded before, or their
 * own colour and pattern; then the first depth3_begin that finds them ready
 * sends them all to the GPU in one go, as depth3_load_surfaces would, and
 * logs the same line. A second begin, depth3_load_surfaces,
 * depth3_unload_surfaces or depth3_shutdown drops a load still on its way
 * (waiting for the jobs that are running). Called where depth3_load_surfaces
 * would be (it allocates). False and nothing started: refused as
 * depth3_load_surfaces refuses, or no memory or threads (logged). */
bool depth3_load_surfaces_begin(Depth3 *d, const Depth3SurfaceSource *sources, int count, Uint32 size);

/* True while a load begun by depth3_load_surfaces_begin is not yet on the
 * GPU: a snapshot or a loading screen can wait for it (its surfaces are not
 * depth3_surface_loaded until then). */
bool depth3_surfaces_loading(const Depth3 *d);

/* Drops every loaded surface (the pass is as depth3_init left it: faces
 * that name a surface are drawn with their colour and pattern). Safe when
 * none is loaded. */
void depth3_unload_surfaces(Depth3 *d);

/* True when surface 'surface' (1..DEPTH3_MAX_SURFACES) has its pictures. */
bool depth3_surface_loaded(const Depth3 *d, int surface);

/* True when a part that wants surface 'surface' should be drawn WITH it:
 * the surface is loaded, or 'd' is a collecting pass (depth3_begin_collect:
 * no GPU, so nothing is ever loaded, and a test must still see the numbers
 * written). The props' skins and the rigs' looks ask this, so a part whose
 * pictures have not arrived is drawn in its own colour, never in the
 * skin's white. */
bool depth3_surface_usable(const Depth3 *d, int surface);

/* Changes a loaded or unloaded surface's look from now on (copied; kept in
 * range: tile above 0, relief 0..4, shine and gloss 0..1, glow from 0).
 * Cheap: a game whose looks are tuned may give them every frame. Nothing
 * on a collecting pass or for a number out of range. */
void depth3_surface_set_look(Depth3 *d, int surface, const Depth3SurfaceLook *look);

/* The look surface 'surface' has now (the default for a number out of range or a pass with no GPU). */
Depth3SurfaceLook depth3_surface_look(const Depth3 *d, int surface);

/* SURFACE: polygons added from now on (depth3_polygon and the shapes built
 * on it) are drawn with surface 'surface' (1..DEPTH3_MAX_SURFACES; 0:
 * none). Their colour tints the picture (white: as painted); their pattern
 * is drawn only if the surface is not loaded. Set it back to 0 when done;
 * depth3_begin does too. Works on a collecting pass (the code is written). */
void depth3_set_surface(Depth3 *d, int surface);

/* ---- Pure helpers (no GPU; the tests use them) ---------------------------- */

/* A material code with a SURFACE: 'code' (depth3_material_code's, with or
 * without depth3_material_shine's part) with its shine taken off and
 * DEPTH3_CODE_SURFACE + DEPTH3_CODE_SHINE x 'surface' put on: the pattern
 * and the detail under it stay. For vertices a game builds itself
 * (depth3_vertices, a retained mesh, the ground's two materials). Surface
 * 0 or out of range: 'code' as it was. Still a whole number a float holds
 * exactly (below 2^21). */
float depth3_material_surface(float code, int surface);

/* The surface a material code names (1..DEPTH3_MAX_SURFACES), 0 if none:
 * taken apart as engine_depth3d.frag does. */
int depth3_material_surface_of(float code);

/* The axis a face with 'normal' is read along: 0 x (a wall facing east or
 * west), 1 y (a floor or a ceiling), 2 z (a wall facing north or south):
 * the normal's largest part, y winning a tie, then x. A slanted face
 * blends in the shader; this is its strongest reading. */
int depth3_surface_axis(Vec3 normal);

/* Where in the pictures the world point 'point' of a face with 'normal'
 * is read: u across, v DOWN the picture, in repeats ('tile': the metres
 * one repeat covers). Seen from the side the normal points to, u always
 * grows to the viewer's right and the picture's top is up on a wall
 * (v = -y / tile), north on a floor, south on a ceiling:
 *   a wall facing east (+x):  u =  z, west:  u = -z
 *   a wall facing north (+z): u = -x, south: u =  x
 *   a floor (+y): u = x, v = -z;  a ceiling: u = x, v = z   (all over tile)
 * The same arithmetic as engine_depth3d.frag's for a face square to an axis. */
Vec2 depth3_surface_uv(Vec3 point, Vec3 normal, float tile);

/* The two world directions, each of length 1, in which u ('tangent', out)
 * and v ('bitangent', out) grow over a face with 'normal': the frame a
 * normal picture's lean is carried into the world with. */
void depth3_surface_frame(Vec3 normal, Vec3 *tangent, Vec3 *bitangent);

/* The normal a texel's lean gives a face: 'normal' (length 1) leant by
 * 'lean_u' and 'lean_v' (-1..1, as a surface picture's r and g decoded:
 * (byte - 128) / 127) times 'relief', along depth3_surface_frame's two
 * directions; length 1. A lean of 0, or a relief of 0: 'normal' itself. */
Vec3 depth3_surface_relief(Vec3 normal, float lean_u, float lean_v, float relief);

/* Packs one surface's decoded FILES into level 0 of its two layers,
 * 'size' texels square each ('colour_out', 'surface_out': size x size x 4
 * bytes, the caller's, written): the colour as it is (alpha 255); the
 * relief's r and g as the lean (g turned over if relief_green_up; 128
 * where there is no relief picture), the shine's grey as b (255 - grey for
 * a roughness map; 0 with no picture), the glow's grey as a (0 with none).
 * Each picture is scaled by the nearest texel. False (nothing written):
 * no colour picture. */
bool depth3_surface_pack(const Depth3SurfacePictures *in, Uint32 size, Uint8 *colour_out, Uint8 *surface_out);

/* The same from pictures in memory: both scaled from px->size to 'size'
 * by the nearest texel; no surface picture: flat, matt, no glow. False
 * (nothing written): no colour picture or a size of 0. */
bool depth3_surface_pack_pixels(const Depth3MaterialPixels *px, Uint32 size, Uint8 *colour_out, Uint8 *surface_out);
