/* =============================================================================
 * systems/gltf_samples.h: five tiny glTF models written from code
 *
 * The engine ships no art, but the glTF reader (systems/gltf_read.h), the
 * poses (systems/gltf_pose.h) and the lit pass's drawing of them
 * (render3d/depth3d_gltf.h) need files to read. These five are WRITTEN, by
 * systems/gltf_write.h, from a few lines of arithmetic, and their every
 * number is known, so the tests can check what is read back:
 *
 *   THE BOX (gltf_sample_box): 2 m wide (x -1..1), 1 m tall (y 0..1), 1 m
 *   deep (z -0.5..0.5); 24 vertices (four a face, each face's own normal
 *   and u, v from 0 to 1 across it), 36 vertex numbers; one material, its
 *   base colour GLTF_SAMPLE_BOX_COLOUR times a picture of
 *   GLTF_SAMPLE_PICTURE x GLTF_SAMPLE_PICTURE texels (a checker of white
 *   and GLTF_SAMPLE_CHECKER grey), a PNG inside the file.
 *
 *   THE BAR (gltf_sample_bar): a square bar 0.2 m thick, standing on the
 *   origin up to y = 2, skinned to TWO joints: "root" at the origin and
 *   "tip" 1 m above it (its child). Its rings at y = 0 and 0.5 follow the
 *   root alone, the ring at y = 1 both halves and halves, the rings at 1.5
 *   and 2 the tip alone. Its material is GLTF_SAMPLE_BAR_COLOUR, no
 *   picture. Three clips:
 *     "bend"      the tip turns about z from 0 to GLTF_SAMPLE_BEND degrees
 *                 over GLTF_SAMPLE_CLIP seconds (keys at 0, half and the end,
 *                 linear): at half time it has turned half way;
 *     "straight"  the tip held unturned (one key): blended with "bend" it
 *                 halves the bend;
 *     "hop"       the root's translation in STEPS (y 0, then 0.5 from half
 *                 time) and its scale on a CUBIC SPLINE from 1 to 2 with flat
 *                 tangents (1.5 at half time).
 *
 *   THE FIGURE (gltf_sample_figure, systems/gltf_samples_figure.c): a
 *   person of 15 boxes, 1.78 m tall, facing +z, on GLTF_SAMPLE_FIGURE_JOINTS
 *   joints: "root" on the ground (the root motion's), "hips" 0.95 m above
 *   it, "spine", "head", "arm_l", "forearm_l", "hand_l" (and _r), "thigh_l",
 *   "shin_l", "foot_l" (and _r): legs of 0.45 + 0.4 m, arms of 0.3 + 0.28 m.
 *   Three clips:
 *     "walk"   GLTF_SAMPLE_WALK_TIME seconds, the root carried straight
 *              ahead (+z) by GLTF_SAMPLE_WALK_TRAVEL, a foot planted while
 *              the other swings (a planted foot does not move in the world);
 *     "run"    the same steps longer and quicker (GLTF_SAMPLE_RUN_TIME,
 *              GLTF_SAMPLE_RUN_TRAVEL), so the two mixed stay in step;
 *     "aim"    a held pose (one key): both arms raised forward.
 *
 *   THE FACE (gltf_sample_face, systems/gltf_samples_face.c): a head of
 *   one box (0.5 m wide and deep, 0.6 m tall from y = 0.2) on two joints,
 *   "neck" at the origin and "head" 0.2 m above it, with two eyes, a mouth
 *   and a wound on its front (+z), four primitives of their own colours,
 *   every vertex on "head" alone. Three MORPH TARGETS, named in the file:
 *     "blink"  the eyes' top edges down by GLTF_SAMPLE_FACE_BLINK onto
 *              their bottom edges (y = GLTF_SAMPLE_FACE_EYE_LOW): shut;
 *     "open"   the mouth's bottom edge (y = GLTF_SAMPLE_FACE_MOUTH_LOW)
 *              down by GLTF_SAMPLE_FACE_OPEN;
 *     "swell"  the wound's centre (GLTF_SAMPLE_FACE_WOUND_X, _Y) out by
 *              GLTF_SAMPLE_FACE_SWELL, its edge midpoints by half that,
 *              their normals leaning out as a dome's.
 *   Two clips: "talk" (the weights alone: open 0, 1, 0 at 0, half and the
 *   end of GLTF_SAMPLE_CLIP, linear) and "nod" (the head about x, 0,
 *   GLTF_SAMPLE_NOD radians, 0).
 *
 *   THE MATERIALS (gltf_sample_materials, systems/gltf_samples_materials.c):
 *   glTF's metallic-roughness model, part by part, every vertex with its
 *   TANGENT (glTF's handedness) and a COLOR_0, standing on y = 0 and facing
 *   +z, one material a part (GLTF_SAMPLE_MATERIALS_PARTS):
 *     parts 0 to 15   a grid of BALLS (radius GLTF_SAMPLE_BALL_RADIUS), row r
 *                     (from the bottom) metallic r / 3, column c roughness
 *                     GLTF_SAMPLE_BALL_ROUGH[c], all of one copper base colour;
 *     part 16         a PANEL of bricks: a base colour picture, a NORMAL
 *                     picture (each brick's bevelled edges), and one picture
 *                     packed as glTF allows (R occlusion: the mortar's
 *                     grooves; G roughness; B metalness 0) read by both the
 *                     occlusion and the metallic-roughness slots;
 *     part 17         a glowing STRIP: an emissive picture of bars, the
 *                     emissive factor GLTF_SAMPLE_STRIP_GLOW and the
 *                     emissive strength extension (GLTF_SAMPLE_STRIP_STRENGTH);
 *     part 18         a LEAF: its shape in the base colour picture's alpha,
 *                     MASK at GLTF_SAMPLE_LEAF_CUTOFF, double-sided;
 *     part 19         a PANE of glass: BLEND, coverage GLTF_SAMPLE_PANE_ALPHA,
 *                     smooth, double-sided, its vertices tinted blue.
 *   GLTF_SAMPLE_MATERIALS_PICTURES pictures in all (PNGs inside the file),
 *   the leaf's clamped at its edges, the others repeating.
 *
 * The labs write all five beside the program when the build makes them
 * (tools/gltf_samples.c); the tests write them into their working folder.
 * Writing is safe as systems/gltf_write.h writes: a failure leaves no file.
 *
 * Example (from tools/gltf_samples.c):
 *     const bool ok = gltf_sample_box(box) && gltf_sample_bar(bar) && gltf_sample_figure(figure) && gltf_sample_face(face) &&
 *                     gltf_sample_materials(materials);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

/* The samples' numbers, for the tests to check what is read back. */
#define GLTF_SAMPLE_BOX_COLOUR_R 0.9f
#define GLTF_SAMPLE_BOX_COLOUR_G 0.5f
#define GLTF_SAMPLE_BOX_COLOUR_B 0.25f
#define GLTF_SAMPLE_BAR_COLOUR_R 0.3f
#define GLTF_SAMPLE_BAR_COLOUR_G 0.6f
#define GLTF_SAMPLE_BAR_COLOUR_B 0.9f
#define GLTF_SAMPLE_BEND 90.0f   /* degrees, the tip's turn at the end of "bend" */
#define GLTF_SAMPLE_CLIP 1.0f    /* seconds, each clip's length */
#define GLTF_SAMPLE_FIGURE_COLOUR_R 0.78f
#define GLTF_SAMPLE_FIGURE_COLOUR_G 0.74f
#define GLTF_SAMPLE_FIGURE_COLOUR_B 0.68f
#define GLTF_SAMPLE_WALK_TIME   1.0f   /* seconds, a cycle of two steps */
#define GLTF_SAMPLE_WALK_TRAVEL 1.2f   /* metres the root moves in it */
#define GLTF_SAMPLE_RUN_TIME    0.7f
#define GLTF_SAMPLE_RUN_TRAVEL  1.8f
#define GLTF_SAMPLE_FACE_BLINK     0.06f   /* metres the eyes' top edges come down at "blink" 1 (the eyes' height) */
#define GLTF_SAMPLE_FACE_OPEN      0.08f   /* metres the mouth's bottom edge goes down at "open" 1 */
#define GLTF_SAMPLE_FACE_SWELL     0.05f   /* metres the wound's centre comes out at "swell" 1 */
#define GLTF_SAMPLE_FACE_EYE_LOW   0.55f   /* the eyes' bottom edges, y */
#define GLTF_SAMPLE_FACE_MOUTH_LOW 0.38f   /* the mouth's bottom edge, y */
#define GLTF_SAMPLE_FACE_WOUND_X   (-0.17f)   /* the wound's centre, x and y (z: the front, 0.252) */
#define GLTF_SAMPLE_FACE_WOUND_Y   0.47f
#define GLTF_SAMPLE_NOD            0.25f   /* radians, the head's turn about x half way through "nod" */
#define GLTF_SAMPLE_BALL_RADIUS    0.32f   /* metres, the material balls' */
#define GLTF_SAMPLE_BALL_ROUGH     { 0.05f, 0.35f, 0.65f, 1.0f }   /* each column's roughness */
#define GLTF_SAMPLE_BALL_COLOUR_R  0.95f   /* the balls' base colour: copper */
#define GLTF_SAMPLE_BALL_COLOUR_G  0.64f
#define GLTF_SAMPLE_BALL_COLOUR_B  0.54f
#define GLTF_SAMPLE_STRIP_GLOW_R   1.0f    /* the strip's emissive factor ... */
#define GLTF_SAMPLE_STRIP_GLOW_G   0.55f
#define GLTF_SAMPLE_STRIP_GLOW_B   0.2f
#define GLTF_SAMPLE_STRIP_STRENGTH 4.0f    /* ... and its emissive strength */
#define GLTF_SAMPLE_LEAF_CUTOFF    0.5f
#define GLTF_SAMPLE_PANE_ALPHA     0.35f
#define GLTF_SAMPLE_NORMAL_SCALE   0.9f    /* the panel's normal picture's scale */
#define GLTF_SAMPLE_OCCLUSION      0.8f    /* ... and its occlusion's strength */
enum {
    GLTF_SAMPLE_PICTURE = 8,      /* the box's picture, texels a side */
    GLTF_SAMPLE_CHECKER = 160,    /* its grey squares' byte (the others 255) */
    GLTF_SAMPLE_BOX_VERTICES = 24,
    GLTF_SAMPLE_BOX_INDICES = 36,
    GLTF_SAMPLE_BAR_RINGS = 5,                                     /* y = 0, 0.5, 1, 1.5, 2 */
    GLTF_SAMPLE_BAR_VERTICES = GLTF_SAMPLE_BAR_RINGS * 4,          /* four corners a ring: 20 */
    GLTF_SAMPLE_BAR_INDICES = (GLTF_SAMPLE_BAR_RINGS - 1) * 4 * 6, /* four sides a segment, two triangles a side: 96 */
    GLTF_SAMPLE_FIGURE_JOINTS = 16,
    GLTF_SAMPLE_FIGURE_VERTICES = 15 * 24,   /* 15 boxes: 360 */
    GLTF_SAMPLE_FIGURE_INDICES = 15 * 36,    /* 540 */
    GLTF_SAMPLE_FACE_PARTS = 4,              /* the head, the eyes, the mouth, the wound */
    GLTF_SAMPLE_FACE_VERTICES = 45,          /* 24 + 8 + 4 + 9 */
    GLTF_SAMPLE_FACE_INDICES = 78,           /* 36 + 12 + 6 + 24 */
    GLTF_SAMPLE_FACE_TARGETS = 3,            /* "blink", "open", "swell" */
    GLTF_SAMPLE_BALLS = 16,                  /* 4 x 4: metallic by row, roughness by column */
    GLTF_SAMPLE_MATERIALS_PARTS = 20,        /* the balls, the panel, the strip, the leaf, the pane */
    GLTF_SAMPLE_PANEL = 16, GLTF_SAMPLE_STRIP = 17, GLTF_SAMPLE_LEAF = 18, GLTF_SAMPLE_PANE = 19,   /* their parts */
    GLTF_SAMPLE_MATERIALS_PICTURES = 5,      /* the panel's colour, packed and normal pictures, the strip's, the leaf's */
    GLTF_SAMPLE_MATERIAL_PICTURE = 64,       /* each picture's texels a side */
};

/* Writes the box to 'path' (BORROWED for the call). False (logged) when it cannot. */
bool gltf_sample_box(const char *path);

/* Writes the bar, its skin and its three clips to 'path'. False (logged) when it cannot. */
bool gltf_sample_bar(const char *path);

/* Writes the figure, its skin and its three clips to 'path'. False (logged) when it cannot. */
bool gltf_sample_figure(const char *path);

/* Writes the face, its skin, its three morph targets and its two clips to 'path'. False (logged) when it cannot. */
bool gltf_sample_face(const char *path);

/* Writes the materials (the balls, the panel, the strip, the leaf and the pane) to 'path'. False (logged) when it cannot. */
bool gltf_sample_materials(const char *path);

/* A picture of 'width' x 'height' texels of four bytes (r, g, b, a, row after
 * row from the top) as a PNG file's bytes in memory, for a sample's file:
 * the caller SDL_frees them; their count in '*bytes'. NULL when it cannot. */
Uint8 *gltf_sample_png(const Uint8 *pixels, int width, int height, Uint32 *bytes);
