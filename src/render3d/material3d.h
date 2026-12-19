/* =============================================================================
 * render3d/material3d.h: ready-made materials (woods, metals, paint, rubber,
 * glass) baked in code for the lit pass's surfaces
 *
 * WHY. A face drawn in one colour reads as a toy. The lit pass can draw a
 * face as a SURFACE instead (render3d/depth3d_surface.h): a colour picture,
 * a relief picture every grain line catches the light by, and how much each
 * texel shines, laid by the world's own axes (no coordinates to author).
 * Decided 2026-12-09: less cartoon, more realism. This makes a few such
 * materials, from code alone (no picture files), for any world to use:
 *
 *   MATERIAL3_SPRUCE      a soundboard's spruce: pale gold, a fine straight
 *                         grain of narrow dark lines (each year's late wood),
 *                         lacquered;
 *   MATERIAL3_ROSEWOOD    a dark, oiled rosewood: brown with wavy darker
 *                         streaks and open pores, for an instrument's sides;
 *   MATERIAL3_BOARD       a matt dark painted board with a haze of old chalk;
 *   MATERIAL3_OAK         a lacquered oak work top: long wandering ring
 *                         bands, open pores strung along the grain, pale ray
 *                         flecks, the lacquer worn duller in patches;
 *   MATERIAL3_ALUMINIUM   brushed, clear anodised aluminium: fine streaks
 *                         along the brush, a faint cloud in the anodising; a
 *                         metal, so its colour is what it mirrors;
 *   MATERIAL3_STEEL       machined steel: fine marks along the cut, a haze
 *                         of handling, short FINE SCRATCHES every way, each
 *                         duller, so the highlights break up on them;
 *   MATERIAL3_ENAMEL      painted metal: a white satin coat (the face's
 *                         colour tints it) with the orange peel of a sprayed
 *                         coat, a slight unevenness, a few chips and scuffs
 *                         to the primer;
 *   MATERIAL3_RUBBER      black, matt, the mould's fine grain;
 *   MATERIAL3_KNURL       a knob's knurled grip: crossed grooves, bright
 *                         diamonds;
 *   MATERIAL3_GLASS_EDGE  the green of soda-lime glass seen edge on.
 *
 * THE GRAIN RUNS ALONG THE PICTURE'S u: on a face looking along z and on a
 * floor, u is the world's x, so a plank laid along x shows its grain along
 * its length (depth3_surface_uv).
 *
 * THE PICTURES are made here, in C, at MATERIAL3_SIZE texels a side
 * (material3_bake: pure, tested headless: they repeat with no seam), and
 * handed to the lit pass once, after its Depth3 is made (materials3_load,
 * all of them at once, each on a thread of its own); a pass with no GPU
 * loads nothing, and a face then keeps its plain colour.
 *
 * THE SURFACE NUMBERS: the materials ARE the lit pass's surfaces 1 to
 * MATERIAL3_COUNT. depth3_load_surfaces loads a whole set, so a program
 * that loads these loads no surfaces of its own (on purpose: one loader).
 *
 * DRAWING IN ONE: the faces drawn between material3_begin and material3_end
 * wear it; the Paint begin returns is white (the picture as made) when the
 * pictures are there, else the plain colour given.
 *
 * Ownership: the pictures are the lit pass's once loaded; nothing is kept
 * here.
 *
 * Example:
 *     materials3_load(d);                             // once, after depth3_init, outside a pass
 *     const Paint wood = material3_begin(d, MATERIAL3_SPRUCE, (Color){ 0.8f, 0.64f, 0.42f, 1 });
 *     shape_box_in(d, &frame, centre, half, wood);
 *     material3_end(d);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "render3d/depth3d.h"
#include "render3d/shape3d.h"

/* The materials (their numbers are the lit pass's surfaces), how many, and their pictures' size. */
enum {
    MATERIAL3_SPRUCE = 1,      /* the lit pass's surface numbers */
    MATERIAL3_ROSEWOOD = 2,
    MATERIAL3_BOARD = 3,
    MATERIAL3_OAK = 4,         /* a work top */
    MATERIAL3_ALUMINIUM = 5,   /* brushed, clear anodised */
    MATERIAL3_STEEL = 6,       /* machined, finely scratched */
    MATERIAL3_ENAMEL = 7,      /* painted metal: white, tinted by the face's colour (material3_tinted) */
    MATERIAL3_RUBBER = 8,
    MATERIAL3_KNURL = 9,       /* a knob's knurled grip */
    MATERIAL3_GLASS_EDGE = 10, /* glass seen edge on: its green */
    MATERIAL3_COUNT = 10,
    MATERIAL3_SIZE = 512,   /* texels a side */
};

/* Makes material 'which' (MATERIAL3_SPRUCE ..) at 'size' texels a side (a power
 * of two) into 'colour' and 'surface' (size x size x 4 bytes each, the
 * caller's): the colour picture (r, g, b; a 255) and the surface picture
 * (r, g the relief's lean along u and v, 128 none; b the shine; a the glow,
 * 0), as depth3_model.h's Depth3MaterialPixels holds them. Pure. False for
 * a number that names none. */
bool material3_bake(int which, Uint32 size, Uint8 *colour, Uint8 *surface);

/* Loads every material into 'd' (once, after depth3_init, outside a pass).
 * Nothing on a pass with no GPU. */
void materials3_load(Depth3 *d);

/* The faces drawn from now on wear material 'which'; returns their Paint:
 * white when the pictures are there (or 'd' collects, as in the tests), else
 * 'plain' (no glow). */
Paint material3_begin(Depth3 *d, int which, Color plain);
/* The same for a material made white to be TINTED (MATERIAL3_ENAMEL: a paint
 * of any colour): the faces wear it, their Paint 'tint' either way. */
Paint material3_tinted(Depth3 *d, int which, Color tint);
/* Ends it: the faces that follow are plain again. */
void material3_end(Depth3 *d);
