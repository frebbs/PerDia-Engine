/* =============================================================================
 * game/lab_surface.h: the SURFACE lab, a room of textured brush faces
 *
 * The lab of render3d/depth3d_surface.h. A small room seen from inside: a
 * brick wall round it, a tiled floor, a concrete ceiling over its back
 * half (the sun comes in at the front and the ceiling's edge shadows the
 * floor), a metal crate with a glowing strip, and a ramp (a slanted face:
 * the readings along two axes blend). Every face is a plain depth3_polygon
 * with NO texture coordinates: the four surfaces are laid over them by
 * their place in the world, so the bricks run on round the corners of the
 * crate and from one wall piece to the next. A lamp circles under the
 * ceiling: the mortar lines and the tiles' edges catch its light (the
 * relief), the tiles and the metal throw its highlight back (the shine).
 *
 * The four surfaces' pictures are baked here from a few lines of
 * arithmetic (the engine ships no art): a height, a colour, a shine and a
 * glow per texel, the height's slope turned into the lean of the relief.
 *
 * FIRE: the surfaces off and on (off: the same faces with their colour and
 * pattern, as before surfaces). ALT: the relief off and on. W or S: the
 * SPECULAR ANTI-ALIASING off and on (Depth3Scene.specular_aa: off, the
 * tiles' bevels and the metal's rivets glitter where they are small on the
 * screen; on, their highlights are widened by how much the normal changes
 * within a pixel). A, D or the arrows: turn the camera.
 *
 * The state is plain numbers; the pictures are drawing state, loaded into
 * the labs' shared pass the first time it is there. The bake is a pure
 * function, so a test can check it with no GPU.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render3d/depth3d.h"
#include "game/lab.h"
#include "game/lab_tick.h"

enum {
    LAB_SURFACE_COUNT   = 5,     /* the baked surfaces: brick, tiles, concrete, metal, and painted plating
                                  * (numbers 1..5; the room uses the first four, PROPS SKIN and MACHINES all) */
    LAB_SURFACE_PICTURE = 512,   /* the baked pictures' texels a side */
};

typedef struct LabSurface {
    float yaw, prev_yaw;   /* the camera's turn, radians (prev_: last tick's, for a smooth draw) */
    bool  plain;           /* true: the surfaces are off (FIRE): colour and pattern only */
    bool  flat;            /* true: the relief is off (ALT) */
    bool  sharp;           /* true: the specular anti-aliasing is off (W or S) */
    bool  pushed;          /* W or S was held last tick: the switch acts once a push */
    int   switches;        /* how many times FIRE, ALT or W / S switched something (the tests read it) */
} LabSurface;

/* Bakes surface 'which' (0 brick, 1 tiles, 2 concrete, 3 metal, 4 painted plating) into two
 * pictures of LAB_SURFACE_PICTURE x LAB_SURFACE_PICTURE x 4 bytes each, as
 * a Depth3MaterialPixels takes them: 'colour' the albedo, 'surface' the
 * relief's lean (r, g), the shine (b) and the glow (a). 'height' is
 * scratch: LAB_SURFACE_PICTURE x LAB_SURFACE_PICTURE floats. All three are
 * the caller's buffers, written. The pictures repeat with no seam. */
void lab_surface_bake(int which, Uint8 *colour, Uint8 *surface, float *height);

/* Gives the baked surfaces to pass 'd' (BORROWED) the first time it is
 * called for it, and their looks every time ('flat': with the relief off).
 * The labs share one pass and a pass holds one set of surfaces, so the
 * labs that draw surfaces (SURFACE, PROPS SKIN, MACHINES) all load THIS
 * set, through this call, before depth3_begin. */
void lab_surface_load(Depth3 *d, bool flat);

/* This lab's entry in the table (made by its LAB_DEFINE, game/lab.h): the World compares with it to know the lab is open. */
extern const LabDef lab_def_surface;
